// One owner of the two media children per installation. USB diagnostics
// stay opt-in and are managed separately by the settings backend.
#define _GNU_SOURCE
#include "rootd_service.h"

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include "../supervisor/restart_window.h"
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static pthread_t worker;
static int owner = -1;
static int (*supervisor_stopping)(void);
static void (*report_workers)(pid_t, pid_t, unsigned);
static atomic_bool ready, stopping;
static const char status_path[] = "/run/allplay-tesla/ready";
static uid_t uid;
static gid_t groups[3];
static char mic[32], pacing[32];
static char *const media_env[] = {
    "HOME=/home/tesla", "DISPLAY=:0.0", "TMPDIR=/tmp", "PATH=/bin:/sbin:/usr/bin:/usr/sbin",
    "PIPEWIRE_RUNTIME_DIR=/var/run/pipewire", "PIPEWIRE_CONFIG_NAME=client.conf",
    "CARPLAY_PREVIEW=1", "ALLPLAY_RAW_TIMING=1", "ALLPLAY_RAW_DECODER=1", "ALLPLAY_RAW_CODEC=1",
    "ALLPLAY_IDLE_PULSE=1", mic, pacing, NULL
};
static char *const rx_args[] = {"./carplay-allplay", "--service", NULL};
static char *const view_args[] = {"./carplay-view", "--layout", "--raw", "1180x1020",
    "--size", "1180x1020", "--host-rect", "1180x1020+0+0", "--offscreen",
    "--qtcar-native", "--heartbeat-fd", "3", NULL};

static long long millis(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

// All paths and credentials are resolved before fork. No inherited rootd
// descriptors (MFi, D-Bus, locks, etc.) may reach a child through exec.
static pid_t launch(char *const argv[], int stream, int pulse) {
    int log = report_workers ? dup(STDERR_FILENO) : open("../media.log",
                   O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (log < 0) { perror("AllPlay service log"); return 0; }
    int max_fd = getdtablesize();
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        if (dup2(log, STDERR_FILENO) < 0 ||
            (stream >= 0 && dup2(stream, STDIN_FILENO) < 0) ||
            (pulse >= 0 && (dup2(stream, STDOUT_FILENO) < 0 ||
                            dup2(pulse, 3) < 0 || fcntl(3, F_SETFD, 0) < 0))) _exit(126);
        // The compatibility launcher's stdout is the status file.
        if (pulse < 0 && dup2(STDERR_FILENO, STDOUT_FILENO) < 0) _exit(126);
        int first = pulse >= 0 ? 4 : 3;
#ifdef SYS_close_range
        if (syscall(SYS_close_range, first, ~0U, 0) < 0)
#endif
            for (int fd = first; fd < max_fd; ++fd) close(fd);
        if (!report_workers && (setgroups(3, groups) || setgid(groups[0]) || setuid(uid))) _exit(126);
        // Credential changes reset PDEATHSIG. Install it after dropping root.
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) _exit(126);
        execve(argv[0], argv, report_workers ? environ : media_env);
        _exit(127);
    }
    close(log);
    if (pid < 0) { perror("AllPlay service fork"); return 0; }
    fprintf(stderr, "service: %s pid=%ld\n", argv[0], (long)pid);
    return pid;
}

static bool exited(pid_t *pid) {
    if (*pid <= 0) return false;
    int status = 0;
    pid_t rc = waitpid(*pid, &status, WNOHANG);
    if (!rc || (rc < 0 && errno == EINTR)) return false;
    fprintf(stderr, "service: pid=%ld exited status=0x%x\n", (long)*pid, status);
    *pid = 0;
    return true;
}

static void stop_child(pid_t *pid) {
    if (*pid <= 0) return;
    kill(*pid, SIGTERM);
    for (int i = 0; i < 30; ++i) {
        if (exited(pid)) return;
        poll(NULL, 0, 50);
    }
    kill(*pid, SIGKILL);
    while (waitpid(*pid, NULL, 0) < 0 && errno == EINTR) {}
    *pid = 0;
}

static void release(int *fd) {
    if (*fd >= 0) close(*fd);
    *fd = -1;
}

// Publish only after the new view has consumed a complete frame. A previous
// run's marker must not outlive its workers. USB has no permanent PID.
static bool publish(pid_t rx, pid_t view, unsigned generation) {
    if (report_workers) {
        report_workers(rx, view, generation);
        return true;
    }
    char path[] = "/run/allplay-tesla/.ready.XXXXXX";
    int fd = mkostemp(path, O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = dprintf(fd, "%ld 0 %ld %ld\n", (long)getpid(),
                      (long)rx, (long)view) > 0;
    if (close(fd) || !ok || rename(path, status_path)) {
        unlink(path);
        return false;
    }
    return true;
}

// Each new view gets a fresh full-duplex stream. Transfer the other end to
// the live receiver once; no pixels, touch events or phone data pass via rootd.
static pid_t start_view(int control, int *heartbeat) {
    int pair[2], pulse[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) return 0;
    pid_t pid = 0;
    if (!pipe2(pulse, O_CLOEXEC | O_NONBLOCK)) {
        char byte = 'V';
        struct iovec io = {&byte, 1};
        union { struct cmsghdr align; char buf[CMSG_SPACE(sizeof(int))]; } data = {0};
        struct msghdr msg = {.msg_iov = &io, .msg_iovlen = 1,
                             .msg_control = data.buf, .msg_controllen = sizeof data.buf};
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &pair[0], sizeof(int));
        if (sendmsg(control, &msg, MSG_NOSIGNAL | MSG_DONTWAIT) == 1)
            pid = launch(view_args, pair[1], pulse[1]);
        if (pid) *heartbeat = pulse[0];
        else close(pulse[0]);
        close(pulse[1]);
    }
    close(pair[0]);
    close(pair[1]);
    return pid;
}

static void clear_status(unsigned generation) {
    if (report_workers) report_workers(0, 0, generation);
    else unlink(status_path);
}

static void *run_children(void *unused) {
    (void)unused;
    pid_t rx = 0, view = 0;
    int control = -1, heartbeat = -1;
    long long retry = 0, last_frame = 0, last_rx = 0, started = 0;
    int delay = 1;
    unsigned generation = 0;
    bool published = false, awaiting_redraw = false;
    RestartWindow failures = {0};
    clear_status(generation);
    while (!stopping && (!supervisor_stopping || !supervisor_stopping())) {
        long long now = millis();
        bool failed = exited(&rx);
        bool view_lost = exited(&view);
        // A pulse belongs to the receiver loop, independent of the display
        // socket. A blocked viewer must not force an audio restart.
        if (control >= 0 && !failed) {
            char pulse;
            ssize_t n = recv(control, &pulse, 1, MSG_DONTWAIT);
            if (n == 1 && pulse == 'P') last_rx = now;
            if (!n || (n < 0 && errno != EAGAIN && errno != EINTR)) failed = true;
        }
        if (view && !failed) {
            char buf[64];
            ssize_t n = read(heartbeat, buf, sizeof buf);
            if (n > 0) {
                last_frame = now;
                awaiting_redraw = false;
                if (!published) published = publish(rx, view, generation);
            } else if (n == 0) {
                view_lost = true;
            }
            if (now - last_frame >= 20000) {
                if (!awaiting_redraw && last_rx && now - last_rx <= 5000) {
                    fputs("service: display stalled, retaining receiver\n", stderr);
                    view_lost = true;
                    awaiting_redraw = true;
                } else {
                    fputs("service: receiver or redraw stalled\n", stderr);
                    failed = true;
                }
            }
        }
        if (ready && !failed && !view_lost && !view && now >= retry) {
            started = last_frame = now;
            if (!rx) {
                int pair[2];
                if (!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) {
                    control = pair[0];
                    rx = launch(rx_args, pair[1], -1);
                    close(pair[1]);
                }
            }
            if (rx) view = start_view(control, &heartbeat);
            if (view) ++generation;
            else failed = true;
        }
        if (failed || view_lost) {
            if (published) clear_status(generation);
            published = false;
            release(&heartbeat);
            stop_child(&view);
            if (failed) {
                release(&control);
                stop_child(&rx);
                awaiting_redraw = false;
                last_rx = 0;
            }
            if (now - started >= 30000) delay = 1;
            int pause = failed && restart_cooldown(&failures, now) ? 60 : delay;
            retry = millis() + pause * 1000;
            if (delay < 16) delay *= 2;
        }
        poll(NULL, 0, 200);
    }
    clear_status(generation);
    release(&control);
    release(&heartbeat);
    stop_child(&view);
    stop_child(&rx);
    return NULL;
}

// Both entry points take the same advisory lock. No lock file in a
// user-writable directory and no extra system service are required.
bool media_claim(void) {
    owner = open(".", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    if (owner >= 0 && flock(owner, LOCK_EX | LOCK_NB) == 0) return true;
    perror("AllPlay media owner");
    release(&owner);
    return false;
}

int media_supervise(int (*stop)(void), void (*report)(pid_t, pid_t, unsigned)) {
    if (geteuid() == 0 || owner < 0 || !stop || !report) return 1;
    supervisor_stopping = stop;
    report_workers = report;
    ready = true;
    run_children(NULL);
    release(&owner);
    return 0;
}

bool rootd_service_start(void) {
    char bin[4096];
    ssize_t n = readlink("/proc/self/exe", bin, sizeof bin);
    if (n <= 0 || (size_t)n >= sizeof bin) return false;
    bin[n] = 0;
    char *base = strrchr(bin, '/');
    if (!base) return false;
    *base = 0;
    if (chdir(bin) || (mkdir("/run/allplay-tesla", 0755) && errno != EEXIST))
        return false;
    struct passwd *user = getpwnam("tesla");
    if (!user || !user->pw_uid) return false;
    uid = user->pw_uid;
    groups[0] = user->pw_gid;
    struct group *g = getgrnam("pipewire");
    if (!g) return false;
    groups[1] = g->gr_gid;
    g = getgrnam("audio");
    if (!g) return false;
    groups[2] = g->gr_gid;
    const char *m = getenv("ALLPLAY_MIC"), *p = getenv("ALLPLAY_PACING");
    snprintf(mic, sizeof mic, "ALLPLAY_MIC=%s", m ? m : "on");
    snprintf(pacing, sizeof pacing, "ALLPLAY_PACING=%s", p ? p : "on");
    if (!media_claim()) return false;
    if (pthread_create(&worker, NULL, run_children, NULL) == 0) return true;
    release(&owner);
    return false;
}

void rootd_service_ready(void) { ready = true; }

void rootd_service_stop(void) {
    stopping = true;
    pthread_join(worker, NULL);
    release(&owner);
}
