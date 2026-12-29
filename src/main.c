/* ps5-presence-server: tells ps5-presence which title is running.
 *
 * Copyright (C) 2026 ZoniBoy00
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Every client gets a line at once, when the title changes and every ten
 * seconds: a title ID such as "PPSA01284", or "No game running." The payload
 * only reads the state of the system, and ignores whatever clients send.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>
#include <time.h>
#include <unistd.h>

#include <ps5/klog.h>

#ifndef VERSION
#define VERSION "dev"
#endif

#define NAME "presence-srv.elf"
#define PORT 8000
#define MAX_CLIENTS 8
#define HEARTBEAT 10   /* seconds between lines when nothing changes */
#define SLEEP_GAP 5    /* a pause this long means the console was resting */
#define TITLE_SIZE 10  /* nine characters and the terminator */

#define LOG(fmt, ...) klog_printf("[ps5-presence-server] " fmt "\n", ##__VA_ARGS__)

/* As seen on firmware 14.40. The SDK's sample has the title ID at offset 20. */
typedef struct {
  uint32_t app_id;
  char unknown1[12];
  char title_id[TITLE_SIZE];
  char unknown2[230]; /* more than the kernel writes */
} app_info_t;

_Static_assert(offsetof(app_info_t, title_id) == 16, "layout of app_info_t");

typedef struct {
  char unused[45];
  char message[3075];
} notification_t;

int sceKernelGetAppInfo(pid_t pid, app_info_t *info);
int sceKernelSendNotificationRequest(int device, notification_t *request,
                                     size_t size, int blocking);
int sceSystemServiceGetAppIdOfRunningBigApp(void);

static void notify(const char *text) {
  notification_t request = {0};
  snprintf(request.message, sizeof request.message, "%s", text);
  sceKernelSendNotificationRequest(0, &request, sizeof request, 0);
}

static time_t now(void) {
  struct timespec ts = {0};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec;
}

/* Returns the process list, to be freed by the caller, or NULL. */
static uint8_t *processes(size_t *size) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
  for (int attempt = 0; attempt < 3; attempt++) {
    *size = 0;
    if (sysctl(mib, 4, NULL, size, NULL, 0)) {
      return NULL;
    }
    *size += 16 * sizeof(struct kinfo_proc); /* it may grow in between */
    uint8_t *list = malloc(*size);
    if (!list) {
      return NULL;
    }
    if (!sysctl(mib, 4, list, size, NULL, 0)) {
      return list;
    }
    free(list);
  }
  return NULL;
}

/* Calls `visit` for each process until it returns true. */
static int each_process(int (*visit)(const struct kinfo_proc *, void *), void *arg) {
  size_t size;
  uint8_t *list = processes(&size);
  int found = 0;
  if (!list) {
    return 0;
  }
  for (size_t at = 0; at + sizeof(int) <= size && !found;) {
    const struct kinfo_proc *process = (const struct kinfo_proc *)(list + at);
    if (process->ki_structsize <= 0 || at + process->ki_structsize > size) {
      break;
    }
    found = visit(process, arg);
    at += process->ki_structsize;
  }
  free(list);
  return found;
}

static int valid_title(const char *id) {
  /* Four letters and five digits. */
  for (int i = 0; i < TITLE_SIZE - 1; i++) {
    if (i < 4 ? id[i] < 'A' || id[i] > 'Z' : id[i] < '0' || id[i] > '9') {
      return 0;
    }
  }
  return id[TITLE_SIZE - 1] == '\0';
}

typedef struct {
  uint32_t app_id;
  char title[TITLE_SIZE];
} search_t;

static int match_app(const struct kinfo_proc *process, void *arg) {
  search_t *search = arg;
  app_info_t info = {0};
  if (sceKernelGetAppInfo(process->ki_pid, &info) || info.app_id != search->app_id ||
      !valid_title(info.title_id)) {
    return 0;
  }
  memcpy(search->title, info.title_id, TITLE_SIZE - 1);
  return 1;
}

/* Writes the line to send, without looking up the title again while the same
 * app keeps running. */
static void current_line(char *line, size_t size) {
  static search_t last;
  int app = sceSystemServiceGetAppIdOfRunningBigApp();
  if (app <= 0) {
    last.app_id = 0;
    snprintf(line, size, "No game running.\n");
    return;
  }
  if (last.app_id != (uint32_t)app) {
    search_t search = {.app_id = (uint32_t)app};
    if (!each_process(match_app, &search)) {
      last.app_id = 0;
      snprintf(line, size, "Failed to get title ID.\n");
      return;
    }
    last = search;
  }
  snprintf(line, size, "%s\n", last.title);
}

static int kill_older(const struct kinfo_proc *process, void *arg) {
  /* On the PS5, thr_set_name also changes the name of the process. */
  if (process->ki_pid != getpid() && !strcmp(process->ki_comm, NAME)) {
    LOG("replacing pid %d", process->ki_pid);
    *(int *)arg |= !kill(process->ki_pid, SIGKILL);
  }
  return 0;
}

static int listen_on(uint16_t port) {
  struct sockaddr_in address = {0};
  int one = 1;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(port);
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  fcntl(fd, F_SETFL, O_NONBLOCK);
  if (bind(fd, (struct sockaddr *)&address, sizeof address) || listen(fd, 4)) {
    int error = errno;
    close(fd);
    errno = error;
    return -1;
  }
  return fd;
}

/* Lines are far smaller than a socket buffer, so a short write means that the
 * client has stopped reading. */
static int send_line(int fd, const char *line) {
  size_t length = strlen(line);
  return send(fd, line, length, MSG_NOSIGNAL) == (ssize_t)length;
}

static void drop(struct pollfd *slot) {
  close(slot->fd);
  slot->fd = -1;
}

static void serve(void) {
  struct pollfd fds[1 + MAX_CLIENTS]; /* the listener comes first */
  char line[32] = "", fresh[32];
  time_t last_sent = 0, last_loop = now();
  int reported = 0;

  for (int i = 0; i <= MAX_CLIENTS; i++) {
    fds[i] = (struct pollfd){.fd = -1, .events = POLLIN};
  }

  for (;;) {
    if (fds[0].fd < 0) {
      fds[0].fd = listen_on(PORT);
      if (fds[0].fd < 0 && !reported) {
        LOG("can't listen on port %d: %s", PORT, strerror(errno));
        notify("PS5 Presence: port 8000 is in use, trying again");
        reported = 1;
      } else if (fds[0].fd >= 0) {
        LOG("version " VERSION " listening on port %d", PORT);
        reported = 0;
      }
    }

    int ready = poll(fds, 1 + MAX_CLIENTS, 1000);
    time_t time = now();
    if (time - last_loop > SLEEP_GAP || (ready < 0 && errno != EINTR)) {
      /* Sockets don't survive rest mode reliably, so start over. */
      LOG("resetting the connections");
      for (int i = 0; i <= MAX_CLIENTS; i++) {
        if (fds[i].fd >= 0) {
          drop(&fds[i]);
        }
      }
      last_loop = time;
      sleep(1);
      continue;
    }
    last_loop = time;

    current_line(fresh, sizeof fresh);
    int changed = strcmp(line, fresh) != 0;
    if (changed) {
      memcpy(line, fresh, sizeof line);
    }
    int due = changed || time - last_sent >= HEARTBEAT;
    if (due) {
      last_sent = time;
    }

    for (int i = 1; i <= MAX_CLIENTS; i++) {
      if (fds[i].fd < 0) {
        continue;
      }
      if (ready > 0 && fds[i].revents) {
        char ignored[256];
        ssize_t n = recv(fds[i].fd, ignored, sizeof ignored, 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
          drop(&fds[i]);
          continue;
        }
      }
      if (due && !send_line(fds[i].fd, line)) {
        drop(&fds[i]);
      }
    }

    if (ready > 0 && fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
      drop(&fds[0]);
    } else if (ready > 0 && fds[0].revents & POLLIN) {
      int client = accept(fds[0].fd, NULL, NULL);
      if (client >= 0) {
        int slot = 1;
        while (slot <= MAX_CLIENTS && fds[slot].fd >= 0) {
          slot++;
        }
        fcntl(client, F_SETFL, O_NONBLOCK);
        if (slot > MAX_CLIENTS || !send_line(client, line)) {
          close(client);
        } else {
          fds[slot].fd = client;
          fds[slot].revents = 0;
        }
      }
    }
  }
}

int main(void) {
  int killed = 0;
  each_process(kill_older, &killed);
  if (killed) {
    sleep(1); /* until its port is free */
  }
  syscall(SYS_thr_set_name, -1, NAME);
  signal(SIGPIPE, SIG_IGN);

  /* The system library prints a line whenever no game is running. */
  int null = open("/dev/null", O_RDWR);
  if (null >= 0) {
    dup2(null, STDOUT_FILENO);
    dup2(null, STDERR_FILENO);
    if (null > STDERR_FILENO) {
      close(null);
    }
  }
  notify("PS5 Presence server " VERSION " is running");
  serve();
}
