#if defined(__linux__)
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <errno.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/event.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#elif defined(_WIN32)
#include <sys/stat.h>
#else
#include <sys/stat.h>
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * Native OS file-watcher shim for Bloody hot_reload_native.
 * - Linux: non-blocking inotify_init1(IN_NONBLOCK | IN_CLOEXEC)
 *   Single-file watches monitor the parent directory filtered by leaf filename
 *   so both in-place writes and atomic rename-over-file writes (std.sys.Fs.write,
 *   vim, VS Code) keep delivering events across inode replacements.
 * - macOS: non-blocking kqueue() + EVFILT_VNODE with automatic re-arm on rename/delete
 * - Windows / fallback: stat mtime + size polling
 */

#if defined(__APPLE__)
typedef struct BhrDirChild {
    char *name;
    size_t name_len;
    int64_t mtime_sec;
    int64_t mtime_nsec;
    uint64_t size;
} BhrDirChild;
#endif

typedef struct BhrWatchEntry {
    char *path;
    size_t path_len;
#if defined(__linux__)
    int wd;
    int is_dir;
    char *leaf_name;
    size_t leaf_len;
#elif defined(__APPLE__)
    int fd;
    int is_dir;
    BhrDirChild *children;
    size_t child_len;
#else
    int64_t mtime_sec;
    int64_t mtime_nsec;
    uint64_t size;
    int valid;
#endif
} BhrWatchEntry;

typedef struct BhrPathItem {
    char *data;
    size_t len;
} BhrPathItem;

typedef struct BhrWatcher {
#if defined(__linux__)
    int inotify_fd;
#elif defined(__APPLE__)
    int kq_fd;
#endif
    BhrWatchEntry *watches;
    size_t watch_len;
    size_t watch_cap;

    BhrPathItem *pending;
    size_t pending_len;
    size_t pending_cap;
} BhrWatcher;

static void bhr_clear_pending(BhrWatcher *w) {
    if (!w) return;
    for (size_t i = 0; i < w->pending_len; ++i) {
        free(w->pending[i].data);
    }
    w->pending_len = 0;
}

static void bhr_push_pending(BhrWatcher *w, const char *path, size_t len) {
    if (!w || !path || len == 0) return;
    for (size_t i = 0; i < w->pending_len; ++i) {
        if (w->pending[i].len == len && memcmp(w->pending[i].data, path, len) == 0) {
            return;
        }
    }
    if (w->pending_len == w->pending_cap) {
        size_t next_cap = w->pending_cap == 0 ? 16 : w->pending_cap * 2;
        BhrPathItem *grown = (BhrPathItem *)realloc(w->pending, next_cap * sizeof(BhrPathItem));
        if (!grown) return;
        w->pending = grown;
        w->pending_cap = next_cap;
    }
    char *copy = (char *)malloc(len + 1);
    if (!copy) return;
    memcpy(copy, path, len);
    copy[len] = '\0';
    w->pending[w->pending_len].data = copy;
    w->pending[w->pending_len].len = len;
    w->pending_len += 1;
}

static int bhr_ensure_watch_cap(BhrWatcher *w) {
    if (w->watch_len < w->watch_cap) return 1;
    size_t next_cap = w->watch_cap == 0 ? 16 : w->watch_cap * 2;
    BhrWatchEntry *grown = (BhrWatchEntry *)realloc(w->watches, next_cap * sizeof(BhrWatchEntry));
    if (!grown) return 0;
    w->watches = grown;
    w->watch_cap = next_cap;
    return 1;
}

#if defined(__APPLE__)
static void bhr_apple_free_children(BhrDirChild *children, size_t len) {
    if (!children) return;
    for (size_t i = 0; i < len; ++i) {
        free(children[i].name);
    }
    free(children);
}

static const BhrDirChild *bhr_apple_find_child(const BhrWatchEntry *entry, const char *name, size_t name_len) {
    for (size_t i = 0; i < entry->child_len; ++i) {
        if (entry->children[i].name_len == name_len &&
            memcmp(entry->children[i].name, name, name_len) == 0) {
            return &entry->children[i];
        }
    }
    return NULL;
}

static void bhr_apple_scan_dir(BhrWatcher *w, BhrWatchEntry *entry, int emit_changes) {
    DIR *dir = opendir(entry->path);
    if (!dir) return;

    BhrDirChild *next = NULL;
    size_t next_len = 0;
    size_t next_cap = 0;
    int has_slash = (entry->path_len > 0 && entry->path[entry->path_len - 1] == '/');

    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
            continue;
        }
        size_t name_len = strlen(name);
        size_t full_len = entry->path_len + (has_slash ? 0u : 1u) + name_len;
        char *full = (char *)malloc(full_len + 1u);
        if (!full) continue;
        memcpy(full, entry->path, entry->path_len);
        size_t pos = entry->path_len;
        if (!has_slash) full[pos++] = '/';
        memcpy(full + pos, name, name_len);
        full[full_len] = '\0';

        struct stat st;
        int64_t mt_sec = 0;
        int64_t mt_nsec = 0;
        uint64_t sz = 0;
        if (stat(full, &st) == 0) {
            mt_sec = (int64_t)st.st_mtimespec.tv_sec;
            mt_nsec = (int64_t)st.st_mtimespec.tv_nsec;
            sz = (uint64_t)st.st_size;
        }

        if (emit_changes) {
            const BhrDirChild *prev = bhr_apple_find_child(entry, name, name_len);
            if (!prev || prev->mtime_sec != mt_sec || prev->mtime_nsec != mt_nsec || prev->size != sz) {
                bhr_push_pending(w, full, full_len);
            }
        }
        free(full);

        if (next_len == next_cap) {
            size_t grown_cap = next_cap == 0 ? 16u : next_cap * 2u;
            BhrDirChild *grown = (BhrDirChild *)realloc(next, grown_cap * sizeof(BhrDirChild));
            if (!grown) continue;
            next = grown;
            next_cap = grown_cap;
        }
        char *name_copy = (char *)malloc(name_len + 1u);
        if (!name_copy) continue;
        memcpy(name_copy, name, name_len + 1u);
        next[next_len].name = name_copy;
        next[next_len].name_len = name_len;
        next[next_len].mtime_sec = mt_sec;
        next[next_len].mtime_nsec = mt_nsec;
        next[next_len].size = sz;
        next_len += 1u;
    }
    closedir(dir);

    bhr_apple_free_children(entry->children, entry->child_len);
    entry->children = next;
    entry->child_len = next_len;
}
#endif

uint64_t bhr_watcher_new(void) {
    BhrWatcher *w = (BhrWatcher *)calloc(1, sizeof(BhrWatcher));
    if (!w) return 0;
#if defined(__linux__)
    w->inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (w->inotify_fd < 0) {
        free(w);
        return 0;
    }
#elif defined(__APPLE__)
    w->kq_fd = kqueue();
    if (w->kq_fd < 0) {
        free(w);
        return 0;
    }
#endif
    return (uint64_t)(uintptr_t)w;
}

void bhr_watcher_destroy(uint64_t handle) {
    if (handle == 0) return;
    BhrWatcher *w = (BhrWatcher *)(uintptr_t)handle;
    bhr_clear_pending(w);
    free(w->pending);
    for (size_t i = 0; i < w->watch_len; ++i) {
#if defined(__linux__)
        free(w->watches[i].leaf_name);
#elif defined(__APPLE__)
        bhr_apple_free_children(w->watches[i].children, w->watches[i].child_len);
        if (w->watches[i].fd >= 0) {
            close(w->watches[i].fd);
        }
#endif
        free(w->watches[i].path);
    }
    free(w->watches);
#if defined(__linux__)
    if (w->inotify_fd >= 0) {
        close(w->inotify_fd);
    }
#elif defined(__APPLE__)
    if (w->kq_fd >= 0) {
        close(w->kq_fd);
    }
#endif
    free(w);
}

uint32_t bhr_watcher_watch(uint64_t handle, const uint8_t *path, size_t len) {
    if (handle == 0 || !path || len == 0) return 0;
    BhrWatcher *w = (BhrWatcher *)(uintptr_t)handle;

    for (size_t i = 0; i < w->watch_len; ++i) {
        if (w->watches[i].path_len == len && memcmp(w->watches[i].path, path, len) == 0) {
            return 1;
        }
    }

    char *cpath = (char *)malloc(len + 1);
    if (!cpath) return 0;
    memcpy(cpath, path, len);
    cpath[len] = '\0';

    if (!bhr_ensure_watch_cap(w)) {
        free(cpath);
        return 0;
    }

#if defined(__linux__)
    uint32_t mask = IN_CLOSE_WRITE | IN_MODIFY | IN_MOVED_TO | IN_CREATE | IN_ATTRIB;
    struct stat st;
    if (stat(cpath, &st) != 0) {
        free(cpath);
        return 0;
    }
    int is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
    int wd = -1;
    char *leaf_copy = NULL;
    size_t leaf_len = 0;

    if (is_dir) {
        wd = inotify_add_watch(w->inotify_fd, cpath, mask);
        if (wd < 0) {
            free(cpath);
            return 0;
        }
    } else {
        const char *last_slash = strrchr(cpath, '/');
        char *parent_dir = NULL;
        const char *leaf = cpath;
        if (last_slash) {
            leaf = last_slash + 1;
            size_t dir_len = (size_t)(last_slash - cpath);
            if (dir_len == 0) {
                parent_dir = (char *)malloc(2);
                if (parent_dir) {
                    parent_dir[0] = '/';
                    parent_dir[1] = '\0';
                }
            } else {
                parent_dir = (char *)malloc(dir_len + 1);
                if (parent_dir) {
                    memcpy(parent_dir, cpath, dir_len);
                    parent_dir[dir_len] = '\0';
                }
            }
        } else {
            parent_dir = (char *)malloc(2);
            if (parent_dir) {
                parent_dir[0] = '.';
                parent_dir[1] = '\0';
            }
        }
        leaf_len = strlen(leaf);
        leaf_copy = (char *)malloc(leaf_len + 1);
        if (!parent_dir || !leaf_copy || leaf_len == 0) {
            free(parent_dir);
            free(leaf_copy);
            free(cpath);
            return 0;
        }
        memcpy(leaf_copy, leaf, leaf_len + 1);
        wd = inotify_add_watch(w->inotify_fd, parent_dir, mask);
        free(parent_dir);
        if (wd < 0) {
            free(leaf_copy);
            free(cpath);
            return 0;
        }
    }

    BhrWatchEntry *entry = &w->watches[w->watch_len++];
    entry->path = cpath;
    entry->path_len = len;
    entry->wd = wd;
    entry->is_dir = is_dir;
    entry->leaf_name = leaf_copy;
    entry->leaf_len = leaf_len;
    return 1;
#elif defined(__APPLE__)
    int fd = open(cpath, O_EVTONLY);
    if (fd < 0) {
        free(cpath);
        return 0;
    }
    struct stat st;
    int is_dir = (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) ? 1 : 0;
    size_t idx = w->watch_len;
    struct kevent kev;
    EV_SET(
        &kev,
        (uintptr_t)fd,
        EVFILT_VNODE,
        EV_ADD | EV_CLEAR,
        NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_RENAME | NOTE_DELETE,
        0,
        (void *)(uintptr_t)idx
    );
    if (kevent(w->kq_fd, &kev, 1, NULL, 0, NULL) < 0) {
        close(fd);
        free(cpath);
        return 0;
    }
    BhrWatchEntry *entry = &w->watches[w->watch_len++];
    entry->path = cpath;
    entry->path_len = len;
    entry->fd = fd;
    entry->is_dir = is_dir;
    entry->children = NULL;
    entry->child_len = 0;
    if (is_dir) {
        bhr_apple_scan_dir(w, entry, 0);
    }
    return 1;
#else
    struct stat st;
    if (stat(cpath, &st) != 0) {
        free(cpath);
        return 0;
    }
    BhrWatchEntry *entry = &w->watches[w->watch_len++];
    entry->path = cpath;
    entry->path_len = len;
    entry->mtime_sec = (int64_t)st.st_mtime;
    entry->mtime_nsec = 0;
    entry->size = (uint64_t)st.st_size;
    entry->valid = 1;
    return 1;
#endif
}

uint32_t bhr_watcher_poll(uint64_t handle) {
    if (handle == 0) return 0;
    BhrWatcher *w = (BhrWatcher *)(uintptr_t)handle;
    bhr_clear_pending(w);

#if defined(__linux__)
    union {
        struct inotify_event align_ev;
        char buf[8192];
    } storage;

    for (;;) {
        ssize_t n = read(w->inotify_fd, storage.buf, sizeof(storage.buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;

        size_t offset = 0;
        while (offset + sizeof(struct inotify_event) <= (size_t)n) {
            const struct inotify_event *ev = (const struct inotify_event *)(storage.buf + offset);
            size_t step = sizeof(struct inotify_event) + (size_t)ev->len;
            if (offset + step > (size_t)n) break;

            size_t name_len = (ev->len > 0 && ev->name[0] != '\0') ? strnlen(ev->name, (size_t)ev->len) : 0;
            for (size_t i = 0; i < w->watch_len; ++i) {
                const BhrWatchEntry *entry = &w->watches[i];
                if (entry->wd != ev->wd) continue;

                if (entry->is_dir) {
                    if (name_len > 0) {
                        int has_slash = (entry->path_len > 0 && entry->path[entry->path_len - 1] == '/');
                        size_t full_len = entry->path_len + (has_slash ? 0 : 1) + name_len;
                        char *full = (char *)malloc(full_len + 1);
                        if (full) {
                            memcpy(full, entry->path, entry->path_len);
                            size_t pos = entry->path_len;
                            if (!has_slash) full[pos++] = '/';
                            memcpy(full + pos, ev->name, name_len);
                            full[full_len] = '\0';
                            bhr_push_pending(w, full, full_len);
                            free(full);
                        }
                    } else {
                        bhr_push_pending(w, entry->path, entry->path_len);
                    }
                } else {
                    if (name_len == entry->leaf_len && entry->leaf_name &&
                        memcmp(ev->name, entry->leaf_name, name_len) == 0) {
                        bhr_push_pending(w, entry->path, entry->path_len);
                    }
                }
            }
            offset += step;
        }
    }
#elif defined(__APPLE__)
    struct kevent events[64];
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    for (;;) {
        int n = kevent(w->kq_fd, NULL, 0, events, 64, &ts);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        for (int i = 0; i < n; ++i) {
            size_t idx = (size_t)(uintptr_t)events[i].udata;
            if (idx < w->watch_len) {
                BhrWatchEntry *entry = &w->watches[idx];
                if (!entry->is_dir) {
                    bhr_push_pending(w, entry->path, entry->path_len);
                }
                if ((events[i].fflags & (NOTE_RENAME | NOTE_DELETE)) != 0) {
                    int new_fd = open(entry->path, O_EVTONLY);
                    if (new_fd >= 0) {
                        close(entry->fd);
                        entry->fd = new_fd;
                        struct kevent rearm;
                        EV_SET(
                            &rearm,
                            (uintptr_t)new_fd,
                            EVFILT_VNODE,
                            EV_ADD | EV_CLEAR,
                            NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_RENAME | NOTE_DELETE,
                            0,
                            (void *)(uintptr_t)idx
                        );
                        kevent(w->kq_fd, &rearm, 1, NULL, 0, NULL);
                    }
                }
            }
        }
        if (n < 64) break;
    }
    for (size_t i = 0; i < w->watch_len; ++i) {
        if (w->watches[i].is_dir) {
            bhr_apple_scan_dir(w, &w->watches[i], 1);
        }
    }
#else
    for (size_t i = 0; i < w->watch_len; ++i) {
        struct stat st;
        if (stat(w->watches[i].path, &st) == 0) {
            int64_t mt = (int64_t)st.st_mtime;
            uint64_t sz = (uint64_t)st.st_size;
            if (!w->watches[i].valid || mt != w->watches[i].mtime_sec || sz != w->watches[i].size) {
                w->watches[i].mtime_sec = mt;
                w->watches[i].size = sz;
                w->watches[i].valid = 1;
                bhr_push_pending(w, w->watches[i].path, w->watches[i].path_len);
            }
        }
    }
#endif

    return (uint32_t)w->pending_len;
}

uint32_t bhr_watcher_get_len(uint64_t handle, uint32_t idx) {
    if (handle == 0) return 0;
    BhrWatcher *w = (BhrWatcher *)(uintptr_t)handle;
    if ((size_t)idx >= w->pending_len) return 0;
    return (uint32_t)w->pending[idx].len;
}

uint32_t bhr_watcher_copy_path(uint64_t handle, uint32_t idx, uint8_t *dst, size_t cap) {
    if (handle == 0 || !dst || cap == 0) return 0;
    BhrWatcher *w = (BhrWatcher *)(uintptr_t)handle;
    if ((size_t)idx >= w->pending_len) return 0;
    size_t len = w->pending[idx].len;
    if (len > cap) len = cap;
    memcpy(dst, w->pending[idx].data, len);
    return (uint32_t)len;
}
