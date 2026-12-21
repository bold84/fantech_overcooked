#ifndef FANTECH_OVERCOOKED_COMMON_H
#define FANTECH_OVERCOOKED_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VID_XBOX360 0x045e
#define PID_XBOX360 0x028e

#define LAUNCHAGENT_LABEL "local.fantech-overcooked"
#define LEGACY_LAUNCHAGENT_LABEL "local.shanwan-x360-wake"

/* usb_wake.c */
int run_usb_daemon(void);
int run_usb_wake_once(void);
int print_usb_controllers_status(void);

/* dll_patch.c */
typedef enum {
    DLL_STATE_NOT_FOUND = 0,
    DLL_STATE_UNPATCHED,
    DLL_STATE_PATCHED_DIRECT,
    DLL_STATE_PATCHED_STEAM,
    DLL_STATE_PATCHED_STEAM_NO_NATIVE,
    DLL_STATE_ERROR
} dll_state_t;

bool find_overcooked_dll(char *out_path, size_t out_size);
dll_state_t inspect_overcooked_dll(const char *dll_path, bool *has_backup);
int run_patch_overcooked(const char *custom_dll, bool use_steam_input, bool disable_native_profiles, bool restore);
int run_status(const char *custom_dll);

#endif
