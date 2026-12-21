#include "common.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define OVERCOOKED_REL "steamapps/common/Overcooked! 2/Overcooked2.app/Contents/Resources/Data/Managed/Assembly-CSharp.dll"

typedef struct {
    const char *old_str;
    const char *new_str;
} patch_pair_t;

/* Core Steam Input macOS virtual gamepad names (up to 4 controllers). */
static const patch_pair_t XBOX_PATCHES[] = {
    { "Microsoft Wireless 360 Controller",             "Microsoft GamePad-1" },
    { "Mad Catz, Inc. Mad Catz FPS Pro GamePad",       "Microsoft GamePad-2" },
    { "Mad Catz, Inc. MadCatz Call of Duty GamePad",   "Microsoft GamePad-3" },
    { "\xC2\xA9" "Microsoft Corporation Controller",   "Microsoft GamePad-4" },
};

/* Optional: neuter built-in macOS native InControl profiles so physical pads
 * (e.g. Logitech Dual Action) cannot double-register alongside Steam Input. */
static const patch_pair_t NATIVE_PATCHES[] = {
    { "BDA PS3 Airflo wired controller",                                         "UnusedPad-01" },
    { " USB,2-axis 8-button gamepad",                                            "UnusedPad-02" },
    { "Zeroplus PS Vibration Feedback Converter",                                "UnusedPad-03" },
    { "Zeroplus PS Vibration Feedback Converter ",                               "UnusedPad-04" },
    { "Logitech Logitech Dual Action",                                           "UnusedPad-05" },
    { "Logitech Gamepad F310",                                                   "UnusedPad-06" },
    { "Logitech Logitech RumblePad 2 USB",                                       "UnusedPad-07" },
    { "Logitech Rumble Gamepad F510",                                            "UnusedPad-08" },
    { "Logitech Logitech Cordless RumblePad 2",                                  "UnusedPad-09" },
    { "Unknown Moga Pro HID",                                                    "UnusedPad-10" },
    { "Unknown Gamepad",                                                         "UnusedPad-11" },
    { "Sony PLAYSTATION(R)3 Controller",                                         "UnusedPad-12" },
    { "SHENGHIC 2009/0708ZXW-V1Inc. PLAYSTATION(R)3Conteroller",                 "UnusedPad-13" },
    { "SZMY-POWER CO.,LTD. GAMEPAD 3 TURBO",                                     "UnusedPad-14" },
    { "Gasia Co.,Ltd PS(R) Gamepad",                                             "UnusedPad-15" },
    { "Unknown Wireless Controller",                                             "UnusedPad-16" },
    { "Sony Computer Entertainment Wireless Controller",                         "UnusedPad-17" },
    { "Sony Interactive Entertainment Wireless Controller",                      "UnusedPad-18" },
    { "Razer Razer Serval",                                                      "UnusedPad-19" },
    { "Unknown Razer Serval",                                                    "UnusedPad-20" },
    { "DragonRise Inc.   Generic   USB  Joystick  ",                             "UnusedPad-21" },
    { "Unknown Zeemote: SteelSeries FREE",                                       "UnusedPad-22" },
    { "Microsoft Xbox One Wired Controller",                                     "UnusedPad-23" },
    { "\xC2\xA9" "Microsoft Corporation Xbox Original Wired Controller",         "UnusedPad-24" },
    { "Sony Interactive Entertainment DUALSHOCK\xC2\xAE" "4 USB Wireless Adaptor", "UnusedPad-25" },
};

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* Encode UTF-8 string (ASCII + BMP Latin-1 like U+00A9 / U+00AE) as .NET #US entry:
 * single-byte length (utf16_bytes + 1) followed by UTF-16LE bytes. */
static size_t encode_dotnet_us(const char *utf8, uint8_t *out, size_t cap) {
    uint8_t u16[256];
    size_t u16_len = 0;
    const unsigned char *p = (const unsigned char *)utf8;
    while (*p) {
        uint32_t cp = 0;
        if (*p < 0x80) {
            cp = *p++;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            cp = ((uint32_t)(p[0] & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
            p += 2;
        } else {
            return 0;
        }
        if (u16_len + 2 > sizeof(u16)) {
            return 0;
        }
        u16[u16_len++] = (uint8_t)(cp & 0xFF);
        u16[u16_len++] = (uint8_t)((cp >> 8) & 0xFF);
    }
    if (u16_len + 1 >= 0x80 || 1 + u16_len > cap) {
        return 0;
    }
    out[0] = (uint8_t)(u16_len + 1);
    memcpy(out + 1, u16, u16_len);
    return 1 + u16_len;
}

static uint8_t *find_bytes(uint8_t *haystack, size_t hlen, const uint8_t *needle, size_t nlen) {
    if (nlen == 0 || nlen > hlen) {
        return NULL;
    }
    size_t limit = hlen - nlen;
    for (size_t i = 0; i <= limit; i++) {
        if (haystack[i] == needle[0] && memcmp(haystack + i, needle, nlen) == 0) {
            return haystack + i;
        }
    }
    return NULL;
}

static uint8_t *read_entire_file(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz <= 0) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);
    uint8_t *buf = malloc((size_t)sz);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *out_len = (size_t)sz;
    return buf;
}

static bool write_entire_file(const char *path, const uint8_t *buf, size_t len) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return false;
    }
    bool ok = fwrite(buf, 1, len, fp) == len;
    if (fclose(fp) != 0) {
        ok = false;
    }
    return ok;
}

static bool copy_file_bytes(const char *src, const char *dst) {
    size_t len = 0;
    uint8_t *buf = read_entire_file(src, &len);
    if (!buf) {
        return false;
    }
    struct stat st;
    bool have_mode = (stat(src, &st) == 0);
    bool ok = write_entire_file(dst, buf, len);
    free(buf);
    if (ok && have_mode) {
        chmod(dst, st.st_mode & 0777);
    }
    return ok;
}

bool find_overcooked_dll(char *out_path, size_t out_size) {
    const char *home = getenv("HOME");
    if (!home) {
        return false;
    }

    /* 1. Default Steam library on macOS */
    char candidate[PATH_MAX];
    snprintf(candidate, sizeof(candidate), "%s/Library/Application Support/Steam/%s", home, OVERCOOKED_REL);
    if (file_exists(candidate)) {
        snprintf(out_path, out_size, "%s", candidate);
        return true;
    }

    /* 2. Parse Steam libraryfolders.vdf for custom library paths */
    char vdf_path[PATH_MAX];
    snprintf(vdf_path, sizeof(vdf_path), "%s/Library/Application Support/Steam/steamapps/libraryfolders.vdf", home);
    FILE *fp = fopen(vdf_path, "r");
    if (!fp) {
        return false;
    }

    char line[2048];
    bool found = false;
    while (fgets(line, sizeof(line), fp)) {
        const char *k = strstr(line, "\"path\"");
        if (!k) {
            continue;
        }
        const char *q1 = strchr(k + 6, '"');
        if (!q1) continue;
        const char *q2 = strchr(q1 + 1, '"');
        if (!q2) continue;

        size_t plen = (size_t)(q2 - (q1 + 1));
        if (plen == 0 || plen >= PATH_MAX - 128) continue;

        char lib[PATH_MAX];
        memcpy(lib, q1 + 1, plen);
        lib[plen] = '\0';

        snprintf(candidate, sizeof(candidate), "%s/%s", lib, OVERCOOKED_REL);
        if (file_exists(candidate)) {
            snprintf(out_path, out_size, "%s", candidate);
            found = true;
            break;
        }
    }
    fclose(fp);
    return found;
}

static bool patch_one_string(uint8_t *data, size_t data_len, const char *old_str, const char *new_str, bool verbose) {
    uint8_t old_pat[256];
    uint8_t new_pat[256];
    size_t old_len = encode_dotnet_us(old_str, old_pat, sizeof(old_pat));
    size_t new_len = encode_dotnet_us(new_str, new_pat, sizeof(new_pat));
    if (old_len == 0 || new_len == 0 || new_len > old_len) {
        return false;
    }

    uint8_t *pos = find_bytes(data, data_len, old_pat, old_len);
    if (!pos) {
        if (find_bytes(data, data_len, new_pat, new_len)) {
            if (verbose) {
                printf("  already patched: '%s'\n", new_str);
            }
            return true;
        }
        return false;
    }

    memcpy(pos, new_pat, new_len);
    /* Zero trailing bytes including the .NET #US terminator byte after old_utf16 */
    size_t zero_count = (old_len - new_len) + 1;
    if ((size_t)(pos - data) + new_len + zero_count <= data_len) {
        memset(pos + new_len, 0x00, zero_count);
    }

    if (verbose) {
        printf("  patched @ 0x%zx: '%s' -> '%s'\n", (size_t)(pos - data), old_str, new_str);
    }
    return true;
}

static bool patch_xbox360_yaxis_il(uint8_t *data, size_t data_len) {
    /* Locate Xbox360MacProfile::.ctor fat method header (flags=0x3013, maxstack=6,
     * codesz=882, localsig=0x11000271) immediately followed by ldarg.0; call base..ctor. */
    static const uint8_t CTOR_HDR_SIG[] = {
        0x13, 0x30, 0x06, 0x00, 0x72, 0x03, 0x00, 0x00, 0x71, 0x02, 0x00, 0x11,
        0x02, 0x28, 0xb8, 0x0f, 0x00, 0x06
    };
    static const uint8_t SET_HANDLE_CALL[] = { 0x6f, 0x20, 0x0d, 0x00, 0x06 };
    static const uint8_t SCALE_NEG1_IL[] = {
        0x0a,                         /* stloc.0            */
        0x06,                         /* ldloc.0            */
        0x22, 0x00, 0x00, 0x80, 0xbf, /* ldc.r4 -1.0f       */
        0x7d, 0x0e, 0x0a, 0x00, 0x04, /* stfld Scale        */
        0x06                          /* ldloc.0            */
    };
    static const uint8_t Y_CALLS[4][6] = {
        { 0x28, 0xc2, 0x0f, 0x00, 0x06, 0xa2 }, /* LeftStickUpMapping    */
        { 0x28, 0xc3, 0x0f, 0x00, 0x06, 0xa2 }, /* LeftStickDownMapping  */
        { 0x28, 0xc6, 0x0f, 0x00, 0x06, 0xa2 }, /* RightStickUpMapping   */
        { 0x28, 0xc7, 0x0f, 0x00, 0x06, 0xa2 }, /* RightStickDownMapping */
    };

    const size_t il_sz = 882;
    uint8_t *search = data;
    size_t rem = data_len;
    uint8_t *il = NULL;

    while (rem >= sizeof(CTOR_HDR_SIG) + il_sz) {
        uint8_t *hit = find_bytes(search, rem, CTOR_HDR_SIG, sizeof(CTOR_HDR_SIG));
        if (!hit) break;
        uint8_t *cand = hit + 12;
        if ((size_t)(cand - data) + il_sz <= data_len &&
            cand[il_sz - 1] == 0x2a &&
            find_bytes(cand, il_sz, Y_CALLS[0], 6) &&
            find_bytes(cand, il_sz, Y_CALLS[3], 6)) {
            il = cand;
            break;
        }
        size_t adv = (size_t)(hit - search) + 1;
        search += adv;
        rem -= adv;
    }

    if (!il) {
        fprintf(stderr, "Error: could not locate Xbox360MacProfile::.ctor IL for Y-axis fix.\n");
        return false;
    }

    uint8_t out[882];
    size_t out_len = 0;
    size_t i = 0;
    int dropped_handles = 0;
    int inverted_axes = 0;

    while (i < il_sz) {
        /* Drop first 5 redundant set_Handle calls (11 bytes each = 55 bytes freed;
         * InputControlMapping::get_Handle falls back cleanly to Target.ToString()). */
        if (dropped_handles < 5 && i + 11 <= il_sz &&
            il[i] == 0x06 && il[i + 1] == 0x72 &&
            memcmp(il + i + 6, SET_HANDLE_CALL, 5) == 0) {
            dropped_handles++;
            i += 11;
            continue;
        }

        /* Inject Scale = -1.0f after each Y-axis stick mapping call, right before stelem.ref (0xa2). */
        bool matched_y = false;
        if (i + 6 <= il_sz && il[i] == 0x28 && il[i + 5] == 0xa2) {
            for (int y = 0; y < 4; y++) {
                if (memcmp(il + i, Y_CALLS[y], 6) == 0) {
                    matched_y = true;
                    break;
                }
            }
        }
        if (matched_y) {
            if (out_len + 5 + sizeof(SCALE_NEG1_IL) + 1 > il_sz) {
                fprintf(stderr, "Error: IL buffer overflow while patching Y-axis.\n");
                return false;
            }
            memcpy(out + out_len, il + i, 5);
            out_len += 5;
            memcpy(out + out_len, SCALE_NEG1_IL, sizeof(SCALE_NEG1_IL));
            out_len += sizeof(SCALE_NEG1_IL);
            out[out_len++] = 0xa2; /* stelem.ref */
            inverted_axes++;
            i += 6;
            continue;
        }

        /* Pad remaining bytes before final ret (0x2a) with nop (0x00). */
        if (i == il_sz - 1 && il[i] == 0x2a) {
            while (out_len < il_sz - 1) {
                out[out_len++] = 0x00;
            }
            out[out_len++] = 0x2a;
            i++;
            continue;
        }

        if (out_len >= il_sz) {
            fprintf(stderr, "Error: IL output exceeded %zu bytes.\n", il_sz);
            return false;
        }
        out[out_len++] = il[i++];
    }

    if (dropped_handles != 5 || inverted_axes != 4 || out_len != il_sz || out[il_sz - 1] != 0x2a) {
        fprintf(stderr, "Error: IL patch sanity check failed (handles=%d, axes=%d, len=%zu).\n",
                dropped_handles, inverted_axes, out_len);
        return false;
    }

    memcpy(il, out, il_sz);
    printf("  patched Xbox360MacProfile::.ctor IL @ 0x%zx: inverted Left/Right Stick Y-axis (Scale = -1.0f)\n",
           (size_t)(il - data));
    return true;
}

dll_state_t inspect_overcooked_dll(const char *dll_path, bool *has_backup) {
    if (has_backup) {
        *has_backup = false;
    }
    if (!dll_path || !file_exists(dll_path)) {
        return DLL_STATE_NOT_FOUND;
    }

    if (has_backup) {
        char bak[PATH_MAX];
        snprintf(bak, sizeof(bak), "%s.bak", dll_path);
        *has_backup = file_exists(bak);
    }

    size_t len = 0;
    uint8_t *data = read_entire_file(dll_path, &len);
    if (!data) {
        return DLL_STATE_ERROR;
    }

    uint8_t shanwan_pat[256];
    size_t shanwan_len = encode_dotnet_us("SHANWAN Controller", shanwan_pat, sizeof(shanwan_pat));
    if (shanwan_len > 0 && find_bytes(data, len, shanwan_pat, shanwan_len)) {
        free(data);
        return DLL_STATE_PATCHED_DIRECT;
    }

    int patched_xbox = 0;
    for (size_t i = 0; i < sizeof(XBOX_PATCHES) / sizeof(XBOX_PATCHES[0]); i++) {
        uint8_t pat[256];
        size_t plen = encode_dotnet_us(XBOX_PATCHES[i].new_str, pat, sizeof(pat));
        if (plen > 0 && find_bytes(data, len, pat, plen)) {
            patched_xbox++;
        }
    }

    uint8_t logi_pat[256];
    size_t logi_len = encode_dotnet_us("UnusedPad-05", logi_pat, sizeof(logi_pat));
    bool native_disabled = (logi_len > 0 && find_bytes(data, len, logi_pat, logi_len) != NULL);

    free(data);

    if (patched_xbox == 4) {
        return native_disabled ? DLL_STATE_PATCHED_STEAM_NO_NATIVE : DLL_STATE_PATCHED_STEAM;
    }
    return DLL_STATE_UNPATCHED;
}

int run_patch_overcooked(const char *custom_dll, bool use_steam_input, bool disable_native_profiles, bool restore) {
    char dll_path[PATH_MAX];
    if (custom_dll && custom_dll[0] != '\0') {
        snprintf(dll_path, sizeof(dll_path), "%s", custom_dll);
    } else if (!find_overcooked_dll(dll_path, sizeof(dll_path))) {
        fprintf(stderr, "Overcooked! 2 Assembly-CSharp.dll not found in Steam libraries.\n");
        fprintf(stderr, "Pass --dll \"/path/to/Assembly-CSharp.dll\" if installed elsewhere.\n");
        return 1;
    }

    if (!file_exists(dll_path)) {
        fprintf(stderr, "DLL not found: %s\n", dll_path);
        return 1;
    }

    char bak_path[PATH_MAX];
    snprintf(bak_path, sizeof(bak_path), "%s.bak", dll_path);

    if (restore) {
        if (!file_exists(bak_path)) {
            fprintf(stderr, "No backup found at %s\n", bak_path);
            return 1;
        }
        if (!copy_file_bytes(bak_path, dll_path)) {
            fprintf(stderr, "Failed to restore %s from %s (%s)\n", dll_path, bak_path, strerror(errno));
            return 1;
        }
        printf("Restored Overcooked! 2 DLL from backup:\n  %s\n", dll_path);
        return 0;
    }

    bool has_bak = false;
    dll_state_t state = inspect_overcooked_dll(dll_path, &has_bak);
    bool already_patched = (state == DLL_STATE_PATCHED_DIRECT ||
                            state == DLL_STATE_PATCHED_STEAM ||
                            state == DLL_STATE_PATCHED_STEAM_NO_NATIVE);

    if (!(already_patched && has_bak)) {
        if (!copy_file_bytes(dll_path, bak_path)) {
            fprintf(stderr, "Failed to create backup %s (%s)\n", bak_path, strerror(errno));
            return 1;
        }
        printf("Backup created: %s\n", bak_path);
    } else {
        printf("Preserving existing clean backup: %s\n", bak_path);
    }

    size_t len = 0;
    uint8_t *data = read_entire_file(bak_path, &len);
    if (!data) {
        fprintf(stderr, "Failed to read %s\n", bak_path);
        return 1;
    }

    printf("Patching %s\n", dll_path);
    if (!use_steam_input) {
        /* Direct HID mode: match physical "SHANWAN Controller" (1-4 pads) via
         * Apple's XboxGamepad.dext and invert stick Y-axis to match InControl. */
        if (!patch_one_string(data, len, "Microsoft Wireless 360 Controller", "SHANWAN Controller", true)) {
            fprintf(stderr, "Error: could not patch Xbox360MacProfile for SHANWAN Controller.\n");
            free(data);
            return 1;
        }
        if (!patch_xbox360_yaxis_il(data, len)) {
            free(data);
            return 1;
        }
    } else {
        size_t xbox_count = sizeof(XBOX_PATCHES) / sizeof(XBOX_PATCHES[0]);
        size_t ok = 0;
        for (size_t i = 0; i < xbox_count; i++) {
            if (patch_one_string(data, len, XBOX_PATCHES[i].old_str, XBOX_PATCHES[i].new_str, true)) {
                ok++;
            }
        }
        if (ok != xbox_count) {
            fprintf(stderr, "Error: only patched %zu/%zu Xbox360MacProfile strings.\n", ok, xbox_count);
            free(data);
            return 1;
        }
        if (disable_native_profiles) {
            size_t nat_count = sizeof(NATIVE_PATCHES) / sizeof(NATIVE_PATCHES[0]);
            size_t nat_ok = 0;
            for (size_t i = 0; i < nat_count; i++) {
                if (patch_one_string(data, len, NATIVE_PATCHES[i].old_str, NATIVE_PATCHES[i].new_str, false)) {
                    nat_ok++;
                }
            }
            printf("  disabled %zu/%zu native macOS profiles (Steam Input only)\n", nat_ok, nat_count);
        }
    }

    struct stat st;
    bool have_mode = (stat(dll_path, &st) == 0);
    if (!write_entire_file(dll_path, data, len)) {
        fprintf(stderr, "Failed to write patched DLL %s (%s)\n", dll_path, strerror(errno));
        free(data);
        return 1;
    }
    if (have_mode) {
        chmod(dll_path, st.st_mode & 0777);
    }
    free(data);

    if (!use_steam_input) {
        printf("Patched Overcooked! 2 for direct SHANWAN HID (%zu bytes; Steam Input no longer needed).\n", len);
    } else {
        printf("Patched Overcooked! 2 for Steam Input (%zu bytes, 4 virtual slots ready).\n", len);
    }
    return 0;
}
