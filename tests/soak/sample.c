/* SPDX-License-Identifier: Apache-2.0 */
/* Process and disk sampling for the soak CSV. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __QNXNTO__
#include <devctl.h>
#include <fcntl.h>
#include <sys/procfs.h>
#endif
#include "soak.h"
#include "stele/journal.h"

#include <time.h>

void sk_usleep(long us)
{
    struct timespec ts = { us / 1000000, (us % 1000000) * 1000L };

    nanosleep(&ts, NULL);
}

static long count_dir(const char *path)
{
    DIR *d = opendir(path);
    struct dirent *de;
    long n = 0;

    if (!d)
        return -1;
    while ((de = readdir(d)) != NULL)
        if (de->d_name[0] != '.')
            n++;
    closedir(d);
    return n;
}

void sk_proc_stats(const char *proc_cmd, long pid, sk_proc_t *out)
{
    out->rss_kb = out->fds = out->threads = out->vm_kb = out->maps = -1;
#ifdef __QNXNTO__
    /* The process manager's figures: MAP_PRIVATE bytes (reported as rss_kb), open
     * connections to servers and files (fds) and threads. Only built for the guest. */
    if (pid && !proc_cmd) {
        char path[48];
        procfs_info info;
        int fd;

        snprintf(path, sizeof path, "/proc/%ld/as", pid);
        fd = open(path, O_RDONLY);
        if (fd >= 0) {
            if (devctl(fd, DCMD_PROC_INFO, &info, sizeof info, NULL) == 0) {
                out->rss_kb = (long)(info.private_mem / 1024);
                out->fds = (long)info.num_fdcons;
                out->threads = (long)info.num_threads;
                /* Total size of all mappings. A transient buffer shows up as a rise that
                 * goes away again; a leak does not go away. */
                int n = 0;

                if (devctl(fd, DCMD_PROC_MAPINFO, NULL, 0, &n) == 0 && n > 0) {
                    procfs_mapinfo *mi = calloc((size_t)n + 16, sizeof *mi);
                    int got = 0;

                    if (mi && devctl(fd, DCMD_PROC_MAPINFO, mi, ((size_t)n + 16) * sizeof *mi, &got) == 0) {
                        unsigned long long tot = 0;

                        for (int i = 0; i < got; i++)
                            tot += mi[i].size;
                        out->vm_kb = (long)(tot / 1024);
                        out->maps = got;
                    }
                    free(mi);
                }
            }
            close(fd);
        }
        return;
    }
#endif
    if (proc_cmd) {
        FILE *p = popen(proc_cmd, "r");
        long a = -1, b = -1, c = -1;

        if (p) {
            if (fscanf(p, "%ld %ld %ld", &a, &b, &c) == 3) {
                out->rss_kb = a;
                out->fds = b;
                out->threads = c;
            }
            pclose(p);
        }
        return;
    }
    {
        char path[96], line[256];
        FILE *f;

        snprintf(path, sizeof path, "/proc/%s/status", pid ? "pid" : "self");
        if (pid)
            snprintf(path, sizeof path, "/proc/%ld/status", pid);
        f = fopen(path, "r");
        if (f) {
            while (fgets(line, sizeof line, f)) {
                if (strncmp(line, "VmRSS:", 6) == 0)
                    out->rss_kb = atol(line + 6);
                else if (strncmp(line, "VmSize:", 7) == 0)
                    out->vm_kb = atol(line + 7);
                else if (strncmp(line, "Threads:", 8) == 0)
                    out->threads = atol(line + 8);
            }
            fclose(f);
        }
        if (pid)
            snprintf(path, sizeof path, "/proc/%ld/fd", pid);
        else
            snprintf(path, sizeof path, "/proc/self/fd");
        out->fds = count_dir(path);
    }
}

void sk_disk_stats(const char *dir, long long *journal, long long *snapshot, long long *total,
                   long long *snap_gen)
{
    DIR *d = dir ? opendir(dir) : NULL;
    struct dirent *de;
    char p[512];
    struct stat st;

    *journal = *snapshot = *total = 0;
    *snap_gen = -1;
    if (!d)
        return;
    while ((de = readdir(d)) != NULL) {
        snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        *total += st.st_size;
        if (strcmp(de->d_name, "journal") == 0)
            *journal = st.st_size;
        else if (strcmp(de->d_name, "snapshot") == 0)
            *snapshot = st.st_size;
    }
    closedir(d);
    if (*snapshot >= STELE_SHDR_SIZE) {
        uint8_t h[STELE_SHDR_SIZE];
        FILE *f;

        snprintf(p, sizeof p, "%s/snapshot", dir);
        f = fopen(p, "rb");
        if (f) {
            uint64_t gen = 0, last = 0;
            uint32_t no = 0, nd = 0;

            if (fread(h, 1, sizeof h, f) == sizeof h && stele_shdr_decode(h, &gen, &last, &no, &nd) == 0)
                *snap_gen = (long long)gen;
            fclose(f);
        }
    }
}
