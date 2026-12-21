#include "common.h"

#include <stdio.h>
#include <string.h>

static void print_usage(const char *prog) {
    printf(
        "Usage: %s <command> [options]\n"
        "\n"
        "Commands:\n"
        "  daemon            Run background IOKit watcher to wake all SHANWAN 045e:028e controllers\n"
        "  wake              Wake all currently connected SHANWAN 045e:028e controllers once\n"
        "  patch-overcooked  Patch Overcooked! 2 Assembly-CSharp.dll for direct SHANWAN HID\n"
        "                      (bypasses macOS Steam virtual GamePad-1/2 bugs; supports 1-4 pads)\n"
        "                      --steam-input              Use Steam Input GamePad-1..4 instead\n"
        "                      --disable-native-profiles  Disable native profiles (with --steam-input)\n"
        "                      --restore                  Restore Assembly-CSharp.dll from .bak\n"
        "                      --dll <path>               Custom path to Assembly-CSharp.dll\n"
        "  status            Show LaunchAgent, controllers, DLL patch, Input Monitoring & Steam status\n"
        "                      --dll <path>               Custom path to Assembly-CSharp.dll\n"
        "  --help            Show this help\n",
        prog);
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "help") == 0) {
        print_usage(argv[0]);
        return argc < 2 ? 1 : 0;
    }

    const char *cmd = argv[1];
    if (strcmp(cmd, "daemon") == 0) {
        return run_usb_daemon();
    }
    if (strcmp(cmd, "wake") == 0) {
        return run_usb_wake_once();
    }
    if (strcmp(cmd, "patch-overcooked") == 0) {
        bool use_steam_input = false;
        bool disable_native = false;
        bool restore = false;
        const char *custom_dll = NULL;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--steam-input") == 0) {
                use_steam_input = true;
            } else if (strcmp(argv[i], "--disable-native-profiles") == 0) {
                disable_native = true;
            } else if (strcmp(argv[i], "--restore") == 0) {
                restore = true;
            } else if (strcmp(argv[i], "--dll") == 0 && i + 1 < argc) {
                custom_dll = argv[++i];
            } else {
                fprintf(stderr, "Unknown option: %s\n", argv[i]);
                return 2;
            }
        }
        return run_patch_overcooked(custom_dll, use_steam_input, disable_native, restore);
    }
    if (strcmp(cmd, "status") == 0) {
        const char *custom_dll = NULL;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--dll") == 0 && i + 1 < argc) {
                custom_dll = argv[++i];
            } else {
                fprintf(stderr, "Unknown option: %s\n", argv[i]);
                return 2;
            }
        }
        return run_status(custom_dll);
    }

    fprintf(stderr, "Unknown command: %s\n", cmd);
    print_usage(argv[0]);
    return 2;
}
