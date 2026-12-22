#include "common.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define SETTLE_DELAY_NS (500LL * 1000LL * 1000LL)
#define RETRY_DELAY_US 500000
#define QUEUE_CAP 64

typedef struct {
    io_service_t service;
    uint32_t location_id;
    int64_t ready_ns;
} wake_job_t;

static volatile sig_atomic_t g_stop = 0;
static CFRunLoopRef g_runloop = NULL;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static wake_job_t g_queue[QUEUE_CAP];
static size_t g_qhead = 0;
static size_t g_qtail = 0;
static size_t g_qcount = 0;

static int64_t monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void log_prefix(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
    printf("[%s.%03ld] ", buf, ts.tv_nsec / 1000000L);
}

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
    if (g_runloop) {
        CFRunLoopStop(g_runloop);
    }
}

static bool copy_string_prop(io_registry_entry_t entry, CFStringRef key, char *out, size_t out_size) {
    CFTypeRef val = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (!val) {
        return false;
    }
    bool ok = false;
    if (CFGetTypeID(val) == CFStringGetTypeID()) {
        ok = CFStringGetCString((CFStringRef)val, out, (CFIndex)out_size, kCFStringEncodingUTF8);
    }
    CFRelease(val);
    return ok;
}

static uint32_t get_u32_prop(io_registry_entry_t entry, CFStringRef key) {
    CFTypeRef val = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (!val) {
        return 0;
    }
    uint32_t out = 0;
    if (CFGetTypeID(val) == CFNumberGetTypeID()) {
        int64_t tmp = 0;
        if (CFNumberGetValue((CFNumberRef)val, kCFNumberSInt64Type, &tmp)) {
            out = (uint32_t)tmp;
        }
    }
    CFRelease(val);
    return out;
}

static bool is_shanwan_service(io_service_t service, char *vendor_out, size_t vendor_size) {
    vendor_out[0] = '\0';
    if (!copy_string_prop(service, CFSTR("USB Vendor Name"), vendor_out, vendor_size)) {
        copy_string_prop(service, CFSTR("kUSBVendorString"), vendor_out, vendor_size);
    }
    return vendor_out[0] != '\0' && strcasecmp(vendor_out, "SHANWAN") == 0;
}

static CFMutableDictionaryRef make_x360_matching_dict(void) {
    CFMutableDictionaryRef dict = IOServiceMatching("IOUSBHostDevice");
    if (!dict) {
        return NULL;
    }
    int32_t vid = VID_XBOX360;
    int32_t pid = PID_XBOX360;
    CFNumberRef vid_num = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &vid);
    CFNumberRef pid_num = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &pid);
    if (!vid_num || !pid_num) {
        if (vid_num) CFRelease(vid_num);
        if (pid_num) CFRelease(pid_num);
        CFRelease(dict);
        return NULL;
    }
    CFDictionarySetValue(dict, CFSTR(kUSBVendorID), vid_num);
    CFDictionarySetValue(dict, CFSTR(kUSBProductID), pid_num);
    CFRelease(vid_num);
    CFRelease(pid_num);
    return dict;
}

static IOReturn send_shanwan_wake_ctrl1(io_service_t service, uint8_t out_buf[20], uint32_t *out_len) {
    IOCFPlugInInterface **plugin = NULL;
    SInt32 score = 0;
    kern_return_t kr = IOCreatePlugInInterfaceForService(
        service,
        kIOUSBDeviceUserClientTypeID,
        kIOCFPlugInInterfaceID,
        &plugin,
        &score);
    if (kr != KERN_SUCCESS || !plugin) {
        return kr != KERN_SUCCESS ? kr : kIOReturnError;
    }

    IOUSBDeviceInterface182 **dev = NULL;
    HRESULT hr = (*plugin)->QueryInterface(
        plugin,
        CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID182),
        (LPVOID *)&dev);
    IODestroyPlugInInterface(plugin);
    if (hr != S_OK || !dev) {
        return kIOReturnNoDevice;
    }

    memset(out_buf, 0, 20);
    IOUSBDevRequestTO req;
    memset(&req, 0, sizeof(req));
    req.bmRequestType = 0xC1;
    req.bRequest = 0x01;
    req.wValue = 0x0100;
    req.wIndex = 0x0000;
    req.wLength = 20;
    req.pData = out_buf;
    req.noDataTimeout = 1000;
    req.completionTimeout = 1000;

    IOReturn ret = (*dev)->DeviceRequestTO(dev, &req);
    *out_len = req.wLenDone;

    (*dev)->Release(dev);
    return ret;
}

static bool wake_service(io_service_t service, uint32_t location_id, bool with_timestamp) {
    uint8_t buf[20];
    uint32_t len = 0;
    IOReturn ret = send_shanwan_wake_ctrl1(service, buf, &len);

    if (ret != kIOReturnSuccess && !g_stop) {
        usleep(RETRY_DELAY_US);
        if (!g_stop) {
            ret = send_shanwan_wake_ctrl1(service, buf, &len);
        }
    }

    if (with_timestamp) {
        log_prefix();
    }
    if (ret == kIOReturnSuccess) {
        printf("loc 0x%08x: SHANWAN wake ctrl1 OK (%u bytes):", location_id, len);
        for (uint32_t i = 0; i < len && i < sizeof(buf); i++) {
            printf(" %02x", buf[i]);
        }
        printf("\n");
        fflush(stdout);
        return true;
    }
    printf("loc 0x%08x: SHANWAN wake ctrl1 FAILED (IOReturn 0x%08x)\n", location_id, (unsigned)ret);
    fflush(stdout);
    return false;
}

static void *worker_main(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_mu);
        while (g_qcount == 0 && !g_stop) {
            pthread_cond_wait(&g_cv, &g_mu);
        }
        if (g_qcount == 0 && g_stop) {
            pthread_mutex_unlock(&g_mu);
            break;
        }
        wake_job_t job = g_queue[g_qhead];
        g_qhead = (g_qhead + 1) % QUEUE_CAP;
        g_qcount--;
        pthread_mutex_unlock(&g_mu);

        int64_t now = monotonic_ns();
        if (job.ready_ns > now && !g_stop) {
            int64_t wait_us = (job.ready_ns - now) / 1000LL;
            while (wait_us > 0 && !g_stop) {
                useconds_t step = wait_us > 50000 ? 50000 : (useconds_t)wait_us;
                usleep(step);
                wait_us -= step;
            }
        }
        if (!g_stop) {
            wake_service(job.service, job.location_id, true);
        }
        IOObjectRelease(job.service);
    }
    return NULL;
}

static void on_device_matched(void *refcon, io_iterator_t iterator) {
    (void)refcon;
    io_service_t service;
    int64_t ready_at = monotonic_ns() + SETTLE_DELAY_NS;

    while ((service = IOIteratorNext(iterator)) != IO_OBJECT_NULL) {
        uint32_t loc = get_u32_prop(service, CFSTR("locationID"));
        char vendor[128];
        if (!is_shanwan_service(service, vendor, sizeof(vendor))) {
            log_prefix();
            printf("loc 0x%08x: skipping non-SHANWAN 045e:028e (vendor='%s')\n",
                   loc, vendor[0] ? vendor : "<none>");
            fflush(stdout);
            IOObjectRelease(service);
            continue;
        }

        pthread_mutex_lock(&g_mu);
        if (g_qcount < QUEUE_CAP) {
            /* Transfer ownership of service to worker thread */
            g_queue[g_qtail].service = service;
            g_queue[g_qtail].location_id = loc;
            g_queue[g_qtail].ready_ns = ready_at;
            g_qtail = (g_qtail + 1) % QUEUE_CAP;
            g_qcount++;
            pthread_cond_signal(&g_cv);
        } else {
            log_prefix();
            printf("loc 0x%08x: wake queue full, dropping event\n", loc);
            fflush(stdout);
            IOObjectRelease(service);
        }
        pthread_mutex_unlock(&g_mu);
    }
}

static void on_device_terminated(void *refcon, io_iterator_t iterator) {
    (void)refcon;
    io_service_t service;
    while ((service = IOIteratorNext(iterator)) != IO_OBJECT_NULL) {
        uint32_t loc = get_u32_prop(service, CFSTR("locationID"));
        char vendor[128];
        if (is_shanwan_service(service, vendor, sizeof(vendor))) {
            log_prefix();
            printf("loc 0x%08x: SHANWAN controller disconnected\n", loc);
            fflush(stdout);
        }
        IOObjectRelease(service);
    }
}

int run_usb_daemon(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    g_runloop = CFRunLoopGetCurrent();

    IONotificationPortRef notify_port = IONotificationPortCreate(kIOMainPortDefault);
    if (!notify_port) {
        fprintf(stderr, "IONotificationPortCreate failed\n");
        return 1;
    }

    CFRunLoopSourceRef rl_source = IONotificationPortGetRunLoopSource(notify_port);
    CFRunLoopAddSource(g_runloop, rl_source, kCFRunLoopDefaultMode);

    pthread_t worker;
    if (pthread_create(&worker, NULL, worker_main, NULL) != 0) {
        fprintf(stderr, "pthread_create failed\n");
        IONotificationPortDestroy(notify_port);
        return 1;
    }

    CFMutableDictionaryRef match_add = make_x360_matching_dict();
    CFMutableDictionaryRef match_rem = make_x360_matching_dict();
    if (!match_add || !match_rem) {
        if (match_add) CFRelease(match_add);
        if (match_rem) CFRelease(match_rem);
        fprintf(stderr, "Failed to create IOKit matching dictionaries\n");
        g_stop = 1;
        pthread_mutex_lock(&g_mu);
        pthread_cond_signal(&g_cv);
        pthread_mutex_unlock(&g_mu);
        pthread_join(worker, NULL);
        IONotificationPortDestroy(notify_port);
        return 1;
    }

    io_iterator_t add_iter = IO_OBJECT_NULL;
    io_iterator_t rem_iter = IO_OBJECT_NULL;

    kern_return_t kr1 = IOServiceAddMatchingNotification(
        notify_port, kIOFirstMatchNotification, match_add, on_device_matched, NULL, &add_iter);
    kern_return_t kr2 = IOServiceAddMatchingNotification(
        notify_port, kIOTerminatedNotification, match_rem, on_device_terminated, NULL, &rem_iter);

    if (kr1 != KERN_SUCCESS || kr2 != KERN_SUCCESS) {
        fprintf(stderr, "IOServiceAddMatchingNotification failed (0x%x / 0x%x)\n",
                (unsigned)kr1, (unsigned)kr2);
        if (add_iter) IOObjectRelease(add_iter);
        if (rem_iter) IOObjectRelease(rem_iter);
        g_stop = 1;
        pthread_mutex_lock(&g_mu);
        pthread_cond_signal(&g_cv);
        pthread_mutex_unlock(&g_mu);
        pthread_join(worker, NULL);
        IONotificationPortDestroy(notify_port);
        return 1;
    }

    log_prefix();
    printf("fantech-overcooked daemon started (pure IOKit, watching all SHANWAN 045e:028e)\n");
    fflush(stdout);

    /* Arm both iterators and wake any already-connected controllers. */
    on_device_matched(NULL, add_iter);
    on_device_terminated(NULL, rem_iter);

    if (!g_stop) {
        CFRunLoopRun();
    }

    g_stop = 1;
    pthread_mutex_lock(&g_mu);
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mu);
    pthread_join(worker, NULL);

    IOObjectRelease(add_iter);
    IOObjectRelease(rem_iter);
    IONotificationPortDestroy(notify_port);

    log_prefix();
    printf("fantech-overcooked daemon stopped\n");
    fflush(stdout);
    return 0;
}

int run_usb_wake_once(void) {
    CFMutableDictionaryRef dict = make_x360_matching_dict();
    if (!dict) {
        fprintf(stderr, "Failed to build IOKit matching dictionary\n");
        return 1;
    }

    io_iterator_t iter = IO_OBJECT_NULL;
    kern_return_t kr = IOServiceGetMatchingServices(kIOMainPortDefault, dict, &iter);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "IOServiceGetMatchingServices failed: 0x%x\n", (unsigned)kr);
        return 1;
    }

    int found = 0;
    int woken = 0;
    io_service_t service;
    while ((service = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
        uint32_t loc = get_u32_prop(service, CFSTR("locationID"));
        char vendor[128];
        if (is_shanwan_service(service, vendor, sizeof(vendor))) {
            found++;
            if (wake_service(service, loc, false)) {
                woken++;
            }
        }
        IOObjectRelease(service);
    }
    IOObjectRelease(iter);

    if (found == 0) {
        printf("No SHANWAN 045e:028e controllers currently connected.\n");
        return 0;
    }
    printf("Woke %d/%d SHANWAN controller(s).\n", woken, found);
    return woken == found ? 0 : 1;
}

static bool get_xbox360_debug_counts(uint32_t target_loc, int64_t *in_count, int64_t *in_time_ns,
                                     bool *driver_matched) {
    *in_count = -1;
    *in_time_ns = -1;
    *driver_matched = false;
    CFMutableDictionaryRef dict = IOServiceMatching("AppleUserHIDDevice");
    if (!dict) {
        return false;
    }
    io_iterator_t iter = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, dict, &iter) != KERN_SUCCESS) {
        return false;
    }

    bool found = false;
    io_registry_entry_t entry;
    while ((entry = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
        uint32_t loc = get_u32_prop(entry, CFSTR("LocationID"));
        if (loc == 0) {
            loc = get_u32_prop(entry, CFSTR("locationID"));
        }
        char cls[128] = {0};
        if (loc == target_loc &&
            copy_string_prop(entry, CFSTR("IOUserClass"), cls, sizeof(cls)) &&
            strcmp(cls, "Xbox360Gamepad") == 0) {
            *driver_matched = true;
            CFTypeRef dbg = IORegistryEntryCreateCFProperty(entry, CFSTR("DebugState"), kCFAllocatorDefault, 0);
            if (dbg && CFGetTypeID(dbg) == CFDictionaryGetTypeID()) {
                CFDictionaryRef d = (CFDictionaryRef)dbg;
                CFNumberRef n_cnt = CFDictionaryGetValue(d, CFSTR("InputReportCount"));
                CFNumberRef n_time = CFDictionaryGetValue(d, CFSTR("InputReportTime"));
                if (n_cnt && CFGetTypeID(n_cnt) == CFNumberGetTypeID()) {
                    CFNumberGetValue(n_cnt, kCFNumberSInt64Type, in_count);
                }
                if (n_time && CFGetTypeID(n_time) == CFNumberGetTypeID()) {
                    CFNumberGetValue(n_time, kCFNumberSInt64Type, in_time_ns);
                }
                found = true;
            }
            if (dbg) CFRelease(dbg);
            IOObjectRelease(entry);
            break;
        }
        IOObjectRelease(entry);
    }
    IOObjectRelease(iter);
    return found;
}

int print_usb_controllers_status(void) {
    CFMutableDictionaryRef dict = make_x360_matching_dict();
    if (!dict) {
        return -1;
    }

    io_iterator_t iter = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, dict, &iter) != KERN_SUCCESS) {
        return -1;
    }

    int count = 0;
    io_service_t service;
    while ((service = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
        uint32_t loc = get_u32_prop(service, CFSTR("locationID"));
        char vendor[128];
        if (!is_shanwan_service(service, vendor, sizeof(vendor))) {
            IOObjectRelease(service);
            continue;
        }
        count++;
        int64_t in_count = -1;
        int64_t in_time_ns = -1;
        bool driver_matched = false;
        if (get_xbox360_debug_counts(loc, &in_count, &in_time_ns, &driver_matched)) {
            const char *state = in_count > 10 ? "AWAKE (streaming inputs)" : "SILENT (needs wake or replug)";
            printf("  #%d  SHANWAN 045e:028e @ 0x%08x  InputReportCount=%lld  last=%.2fs ago  [%s]\n",
                   count, loc, (long long)in_count,
                   in_time_ns >= 0 ? (double)in_time_ns / 1e9 : -1.0,
                   state);
        } else if (driver_matched) {
            printf("  #%d  SHANWAN 045e:028e @ 0x%08x  [Xbox360Gamepad matched; live report counters unavailable on this macOS]\n",
                   count, loc);
        } else {
            printf("  #%d  SHANWAN 045e:028e @ 0x%08x  [Xbox360Gamepad driver not matched]\n",
                   count, loc);
        }
        IOObjectRelease(service);
    }
    IOObjectRelease(iter);

    if (count == 0) {
        printf("  (none connected right now)\n");
    }
    return count;
}
