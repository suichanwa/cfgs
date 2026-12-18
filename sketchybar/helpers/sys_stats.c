#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <unistd.h>

#ifndef kIOMainPortDefault
#define kIOMainPortDefault MACH_PORT_NULL
#endif

static void read_mode_file(const char *path, const char *fallback, char *buf, size_t n) {
    snprintf(buf, n, "%s", fallback);
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(buf, (int)n, f)) {
        size_t len = strlen(buf);
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
            buf[--len] = '\0';
        }
    }
    fclose(f);
    if (buf[0] == '\0') {
        snprintf(buf, n, "%s", fallback);
    }
}

static int get_cpu_pct(void) {
    host_cpu_load_info_data_t cpu_info;
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(mach_host_self(), HOST_CPU_LOAD_INFO, (host_info_t)&cpu_info, &count) != KERN_SUCCESS) {
        return 0;
    }

    uint64_t u = cpu_info.cpu_ticks[CPU_STATE_USER];
    uint64_t s = cpu_info.cpu_ticks[CPU_STATE_SYSTEM];
    uint64_t i = cpu_info.cpu_ticks[CPU_STATE_IDLE];
    uint64_t n = cpu_info.cpu_ticks[CPU_STATE_NICE];

    uint64_t pu = 0, ps = 0, pi = 0, pn = 0;
    int has_prev = 0;
    FILE *f = fopen("/tmp/.sketchybar_cpu", "r");
    if (f) {
        if (fscanf(f, "%llu %llu %llu %llu", &pu, &ps, &pi, &pn) == 4) {
            has_prev = 1;
        }
        fclose(f);
    }

    f = fopen("/tmp/.sketchybar_cpu", "w");
    if (f) {
        fprintf(f, "%llu %llu %llu %llu\n", u, s, i, n);
        fclose(f);
    }

    if (!has_prev) return 0;

    uint64_t du = (u >= pu) ? (u - pu) : 0;
    uint64_t ds = (s >= ps) ? (s - ps) : 0;
    uint64_t di = (i >= pi) ? (i - pi) : 0;
    uint64_t dn = (n >= pn) ? (n - pn) : 0;
    uint64_t total = du + ds + di + dn;
    if (total == 0) return 0;

    return (int)(((du + ds + dn) * 100 + total / 2) / total);
}

static int get_gpu_pct(void) {
    CFMutableDictionaryRef match = IOServiceMatching("IOAccelerator");
    if (!match) return 0;

    io_iterator_t iterator;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &iterator) != kIOReturnSuccess) {
        return 0;
    }

    io_registry_entry_t regEntry;
    int max_util = -1;

    while ((regEntry = IOIteratorNext(iterator)) != 0) {
        CFMutableDictionaryRef props = NULL;
        if (IORegistryEntryCreateCFProperties(regEntry, &props, kCFAllocatorDefault, kNilOptions) == kIOReturnSuccess && props) {
            CFDictionaryRef perfStats = (CFDictionaryRef)CFDictionaryGetValue(props, CFSTR("PerformanceStatistics"));
            if (perfStats && CFGetTypeID(perfStats) == CFDictionaryGetTypeID()) {
                const CFStringRef keys[] = {
                    CFSTR("Device Utilization %"),
                    CFSTR("Device Utilization % at cur p-state"),
                    CFSTR("GPU Core Utilization")
                };
                for (int k = 0; k < 3; k++) {
                    CFNumberRef utilNum = (CFNumberRef)CFDictionaryGetValue(perfStats, keys[k]);
                    if (utilNum && CFGetTypeID(utilNum) == CFNumberGetTypeID()) {
                        int util = 0;
                        CFNumberGetValue(utilNum, kCFNumberIntType, &util);
                        if (util > max_util) {
                            max_util = util;
                            break;
                        }
                    }
                }
            }
            CFRelease(props);
        }
        IOObjectRelease(regEntry);
    }
    IOObjectRelease(iterator);

    if (max_util < 0) return 0;
    if (max_util > 100) return 100;
    return max_util;
}

static void get_ram(const char *mode, char *buf, size_t n, int *out_pct) {
    vm_statistics64_data_t vm_stat;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info_t)&vm_stat, &count) != KERN_SUCCESS) {
        snprintf(buf, n, "0.0G");
        if (out_pct) *out_pct = 0;
        return;
    }

    vm_size_t page_size = 4096;
    host_page_size(mach_host_self(), &page_size);

    uint64_t app_pages = (vm_stat.internal_page_count > vm_stat.purgeable_count)
                         ? (vm_stat.internal_page_count - vm_stat.purgeable_count)
                         : 0;
    uint64_t used_bytes = (app_pages + (uint64_t)vm_stat.wire_count + (uint64_t)vm_stat.compressor_page_count) * page_size;
    uint64_t total_bytes = 0;
    size_t len = sizeof(total_bytes);
    sysctlbyname("hw.memsize", &total_bytes, &len, NULL, 0);

    double used_gb = (double)used_bytes / (1024.0 * 1024.0 * 1024.0);
    double total_gb = (double)total_bytes / (1024.0 * 1024.0 * 1024.0);
    int percent = total_bytes > 0 ? (int)((double)used_bytes / (double)total_bytes * 100.0) : 0;
    if (out_pct) *out_pct = percent;

    if (mode && strcmp(mode, "pct") == 0) {
        snprintf(buf, n, "%d%%", percent);
    } else if (mode && strcmp(mode, "full") == 0) {
        snprintf(buf, n, "%.1f/%.0fG", used_gb, total_gb);
    } else {
        snprintf(buf, n, "%.1fG", used_gb);
    }
}

static void get_swap(const char *mode, char *buf, size_t n, int *out_is_gb) {
    struct xsw_usage swap;
    size_t len = sizeof(swap);
    if (out_is_gb) *out_is_gb = 0;

    if (sysctlbyname("vm.swapusage", &swap, &len, NULL, 0) != 0) {
        snprintf(buf, n, "0B");
        return;
    }

    double used_bytes = (double)swap.xsu_used;
    double total_bytes = (double)swap.xsu_total;

    if (mode && strcmp(mode, "full") == 0) {
        double used_gb = used_bytes / (1024.0 * 1024.0 * 1024.0);
        if (used_bytes > 0 && used_gb >= 1.0 && out_is_gb) *out_is_gb = 1;
        snprintf(buf, n, "%.1f/%.1fG", used_gb, total_bytes / (1024.0 * 1024.0 * 1024.0));
        return;
    }

    if (used_bytes == 0) {
        snprintf(buf, n, "0B");
    } else if (used_bytes < 1024.0 * 1024.0) {
        snprintf(buf, n, "%.0fK", used_bytes / 1024.0);
    } else if (used_bytes < 1024.0 * 1024.0 * 1024.0) {
        snprintf(buf, n, "%.0fM", used_bytes / (1024.0 * 1024.0));
    } else {
        if (out_is_gb) *out_is_gb = 1;
        snprintf(buf, n, "%.1fG", used_bytes / (1024.0 * 1024.0 * 1024.0));
    }
}

static void get_disk(char *buf, size_t n, double *out_avail_gb) {
    struct statvfs st;
    if (statvfs("/System/Volumes/Data", &st) != 0 && statvfs("/", &st) != 0) {
        snprintf(buf, n, "0.0G");
        if (out_avail_gb) *out_avail_gb = 0.0;
        return;
    }

    double avail_bytes = (double)st.f_bavail * (double)st.f_frsize;
    double avail_gb = avail_bytes / (1024.0 * 1024.0 * 1024.0);
    if (out_avail_gb) *out_avail_gb = avail_gb;

    if (avail_gb < 1.0) {
        snprintf(buf, n, "%.0fM", avail_bytes / (1024.0 * 1024.0));
    } else {
        snprintf(buf, n, "%.1fG", avail_gb);
    }
}

static int push_bar(void) {
    char cpu_label[16], gpu_label[16], ram_label[32], swap_label[32], disk_label[32];
    char cpu_color[32], gpu_color[32], ram_color[32], swap_color[32], disk_color[32];
    char ram_mode[16], swap_mode[16];

    read_mode_file("/tmp/.sketchybar_ram_mode", "gb", ram_mode, sizeof(ram_mode));
    read_mode_file("/tmp/.sketchybar_swap_mode", "used", swap_mode, sizeof(swap_mode));

    int cpu_pct = get_cpu_pct();
    snprintf(cpu_label, sizeof(cpu_label), "label=%d%%", cpu_pct);
    const char *c_hex = (cpu_pct >= 80) ? "0xfff38ba8" : (cpu_pct >= 50) ? "0xfffab387" : "0xff89b4fa";
    snprintf(cpu_color, sizeof(cpu_color), "icon.color=%s", c_hex);

    int gpu_pct = get_gpu_pct();
    snprintf(gpu_label, sizeof(gpu_label), "label=%d%%", gpu_pct);
    const char *g_hex = (gpu_pct >= 80) ? "0xfff38ba8" : (gpu_pct >= 50) ? "0xfffab387" : "0xff94e2d5";
    snprintf(gpu_color, sizeof(gpu_color), "icon.color=%s", g_hex);

    char ram_val[24];
    int ram_pct = 0;
    get_ram(ram_mode, ram_val, sizeof(ram_val), &ram_pct);
    snprintf(ram_label, sizeof(ram_label), "label=%s", ram_val);
    snprintf(ram_color, sizeof(ram_color), "icon.color=%s", (ram_pct >= 95) ? "0xfff38ba8" : "0xffa6e3a1");

    char swap_val[24];
    int swap_is_gb = 0;
    get_swap(swap_mode, swap_val, sizeof(swap_val), &swap_is_gb);
    snprintf(swap_label, sizeof(swap_label), "label=%s", swap_val);
    snprintf(swap_color, sizeof(swap_color), "icon.color=%s", swap_is_gb ? "0xfff9e2af" : "0xffcba6f7");

    char disk_val[24];
    double disk_gb = 0.0;
    get_disk(disk_val, sizeof(disk_val), &disk_gb);
    snprintf(disk_label, sizeof(disk_label), "label=%s", disk_val);
    const char *d_hex = (disk_gb < 10.0) ? "0xfff38ba8" : (disk_gb < 25.0) ? "0xfff9e2af" : "0xff89dceb";
    snprintf(disk_color, sizeof(disk_color), "icon.color=%s", d_hex);

    char *argv[] = {
        "sketchybar",
        "--set", "cpu", cpu_color, cpu_label,
        "--set", "gpu", gpu_color, gpu_label,
        "--set", "ram", ram_color, ram_label,
        "--set", "swap", swap_color, swap_label,
        "--set", "disk", disk_color, disk_label,
        NULL
    };

    if (access("/usr/local/bin/sketchybar", X_OK) == 0) {
        execv("/usr/local/bin/sketchybar", argv);
    } else if (access("/opt/homebrew/bin/sketchybar", X_OK) == 0) {
        execv("/opt/homebrew/bin/sketchybar", argv);
    }
    execvp("sketchybar", argv);
    return 1;
}

int main(int argc, char **argv) {
    char buf[32];

    if (argc < 2) {
        printf("%d%%\n", get_cpu_pct());
        return 0;
    }

    if (strcmp(argv[1], "bar") == 0) {
        return push_bar();
    } else if (strcmp(argv[1], "cpu") == 0) {
        printf("%d%%\n", get_cpu_pct());
    } else if (strcmp(argv[1], "gpu") == 0) {
        printf("%d%%\n", get_gpu_pct());
    } else if (strcmp(argv[1], "ram") == 0) {
        get_ram(argc > 2 ? argv[2] : NULL, buf, sizeof(buf), NULL);
        printf("%s\n", buf);
    } else if (strcmp(argv[1], "swap") == 0) {
        get_swap(argc > 2 ? argv[2] : NULL, buf, sizeof(buf), NULL);
        printf("%s\n", buf);
    } else if (strcmp(argv[1], "disk") == 0) {
        get_disk(buf, sizeof(buf), NULL);
        printf("%s\n", buf);
    } else {
        printf("Usage: %s [bar|cpu|gpu|ram [pct|full]|swap [full]|disk]\n", argv[0]);
        return 1;
    }
    return 0;
}
