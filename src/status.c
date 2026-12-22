#include "common.h"

#include <dirent.h>
#include <limits.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void print_launchagent_status(void) {
    char cmd[256];
    snprintf(cmd, sizeof(cmd),
             "launchctl print gui/%u/%s 2>/dev/null",
             (unsigned)getuid(), LAUNCHAGENT_LABEL);
    FILE *fp = popen(cmd, "r");
    if (!fp) {
        printf("  unknown (launchctl failed)\n");
        return;
    }

    char line[512];
    char state[64] = {0};
    char pid[32] = {0};
    while (fgets(line, sizeof(line), fp)) {
        char *p = strstr(line, "state = ");
        if (p && !state[0]) {
            sscanf(p + 8, "%63[^\n]", state);
            state[strcspn(state, "\r\n")] = '\0';
        }
        p = strstr(line, "pid = ");
        if (p && !pid[0]) {
            sscanf(p + 6, "%31s", pid);
        }
    }
    int rc = pclose(fp);

    if (rc == 0 && state[0]) {
        if (pid[0]) {
            printf("  %s: %s (PID %s)\n", LAUNCHAGENT_LABEL, state, pid);
        } else {
            printf("  %s: %s\n", LAUNCHAGENT_LABEL, state);
            printf("    (wake daemon not running: controllers stay silent until it starts;\n"
                   "     run: launchctl kickstart gui/%u/%s)\n",
                   (unsigned)getuid(), LAUNCHAGENT_LABEL);
        }
    } else {
        printf("  %s: NOT LOADED\n", LAUNCHAGENT_LABEL);
    }
}

static void print_tcc_status(void) {
    const char *db_path = "file:/Library/Application Support/com.apple.TCC/TCC.db?mode=ro";
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL) != SQLITE_OK) {
        printf("  Unable to read system TCC.db (check System Settings manually)\n");
        if (db) sqlite3_close(db);
        return;
    }

    const char *sql =
        "SELECT client, auth_value FROM access "
        "WHERE service = 'kTCCServiceListenEvent' "
        "AND (client = 'unity.Team17.Overcooked2' OR client = 'com.valvesoftware.steam')";
    sqlite3_stmt *stmt = NULL;
    int oc_val = -1;
    int steam_val = -1;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *client = (const char *)sqlite3_column_text(stmt, 0);
            int val = sqlite3_column_int(stmt, 1);
            if (client && strcmp(client, "unity.Team17.Overcooked2") == 0) {
                oc_val = val;
            } else if (client && strcmp(client, "com.valvesoftware.steam") == 0) {
                steam_val = val;
            }
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);

    const char *oc_str = (oc_val == 2) ? "ALLOWED" : (oc_val == 0 ? "DENIED (toggle ON in System Settings!)" : "NOT SET (add & enable in System Settings)");
    const char *st_str = (steam_val == 2) ? "ALLOWED" : (steam_val == 0 ? "DENIED (toggle ON in System Settings!)" : "not listed (usually OK; enable if Steam misses input)");
    printf("  Overcooked2 (unity.Team17.Overcooked2): %s\n", oc_str);
    printf("  Steam       (com.valvesoftware.steam):  %s\n", st_str);
}

static void print_steam_input_status(void) {
    const char *home = getenv("HOME");
    if (!home) {
        return;
    }
    char udir[PATH_MAX];
    snprintf(udir, sizeof(udir), "%s/Library/Application Support/Steam/userdata", home);
    DIR *d = opendir(udir);
    if (!d) {
        printf("  Steam userdata not found\n");
        return;
    }

    bool any = false;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char cfg[PATH_MAX];
        snprintf(cfg, sizeof(cfg), "%s/%s/config/localconfig.vdf", udir, ent->d_name);
        FILE *fp = fopen(cfg, "r");
        if (!fp) continue;

        char line[1024];
        bool in_728880 = false;
        int depth = 0;
        int val = -1;
        while (fgets(line, sizeof(line), fp)) {
            if (!in_728880) {
                if (strstr(line, "\"728880\"")) {
                    in_728880 = true;
                    depth = 0;
                }
            } else {
                if (strchr(line, '{')) depth++;
                if (strchr(line, '}')) {
                    depth--;
                    if (depth <= 0) in_728880 = false;
                }
                char *p = strstr(line, "\"UseSteamControllerConfig\"");
                if (p) {
                    char *q1 = strchr(p + 26, '"');
                    if (q1) val = atoi(q1 + 1);
                }
            }
        }
        fclose(fp);
        any = true;
        const char *label = (val == 2) ? "ENABLED (2 - OK, though Disable Steam Input is recommended in Direct HID mode)" :
                            (val == 0) ? "DISABLED (0 - ideal for Direct HID mode)" :
                            (val == 1) ? "USE DEFAULT (1 - ideal for Direct HID mode)" :
                                         "default/unset (ideal for Direct HID mode)";
        printf("  Steam user %s Overcooked! 2 (728880): %s\n", ent->d_name, label);
    }
    closedir(d);
    if (!any) {
        printf("  No Steam user profiles found yet\n");
    }
}

int run_status(const char *custom_dll) {
    printf("=== LaunchAgent ===\n");
    print_launchagent_status();

    printf("\n=== Connected SHANWAN Controllers (045e:028e) ===\n");
    print_usb_controllers_status();

    printf("\n=== Overcooked! 2 InControl Patch ===\n");
    char dll_path[PATH_MAX] = {0};
    bool found = false;
    if (custom_dll && custom_dll[0]) {
        snprintf(dll_path, sizeof(dll_path), "%s", custom_dll);
        found = true;
    } else {
        found = find_overcooked_dll(dll_path, sizeof(dll_path));
    }

    if (!found) {
        printf("  Overcooked! 2 not found in Steam libraries\n");
    } else {
        bool has_bak = false;
        dll_state_t st = inspect_overcooked_dll(dll_path, &has_bak);
        const char *st_str =
            (st == DLL_STATE_PATCHED_DIRECT)          ? "PATCHED (Direct SHANWAN Controller + Y-axis fix)" :
            (st == DLL_STATE_PATCHED_STEAM)           ? "PATCHED (Steam Input GamePad-1..4)" :
            (st == DLL_STATE_PATCHED_STEAM_NO_NATIVE) ? "PATCHED (Steam Input GamePad-1..4, native profiles disabled)" :
            (st == DLL_STATE_UNPATCHED)               ? "UNPATCHED" :
            (st == DLL_STATE_NOT_FOUND)               ? "NOT FOUND" : "ERROR";
        printf("  Status: %s (backup: %s)\n", st_str, has_bak ? "present" : "missing");
        printf("  DLL:    %s\n", dll_path);
    }

    printf("\n=== macOS Input Monitoring (TCC) ===\n");
    print_tcc_status();

    printf("\n=== Steam Input (Overcooked! 2) ===\n");
    print_steam_input_status();

    return 0;
}
