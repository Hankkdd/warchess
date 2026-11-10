#include "spawn.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int try_connect(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    int ok = connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0;
    close(fd);
    return ok;
}

pid_t spawn_server(int heartbeat, int turn_limit, int grace, const char *log_path, int *port)
{
    /* 不同測試程式用不同的 port，避免同時跑時撞在一起 */
    *port = 20000 + (getpid() * 7) % 20000;
    char ps[16], hb[16], tl[16], gr[16], wp[16];
    snprintf(ps, sizeof(ps), "%d", *port);
    snprintf(wp, sizeof(wp), "%d", *port + 1); /* 網頁 port 用下一號 */
    snprintf(hb, sizeof(hb), "%d", heartbeat);
    snprintf(tl, sizeof(tl), "%d", turn_limit);
    snprintf(gr, sizeof(gr), "%d", grace);

    pid_t pid = fork();
    if (pid == 0) {
        if (!freopen(log_path, "w", stderr))
            _exit(127);
        /* -a 0：對電腦時 bot 不停頓，測試才不會跑很久 */
        execl("./bin/server", "server", "-t", hb, "-T", tl, "-g", gr, "-w", wp, "-a", "0", ps, (char *)NULL);
        _exit(127);
    }
    for (int i = 0; i < 50; i++) {
        if (try_connect(*port))
            return pid;
        struct timespec ts = {0, 100000000L};
        nanosleep(&ts, NULL);
    }
    fprintf(stderr, "server 沒有啟動，看 %s\n", log_path);
    kill(pid, SIGTERM);
    exit(1);
}

int stop_server(pid_t pid)
{
    int status;
    int alive = waitpid(pid, &status, WNOHANG) == 0;
    kill(pid, SIGTERM);
    waitpid(pid, &status, 0);
    return alive;
}
