#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void hang(void)
{
    for (;;) __asm__ volatile("" ::: "memory");
}

int main(void)
{
    char hello[16];
    if (!fgets(hello, sizeof hello, stdin) || strcmp(hello, "GPX/1\n"))
        return 2;
#ifdef INCOMPATIBLE
    puts("GPX/2");
    return 0;
#endif
    puts("GPX/1");
    fflush(stdout);
    int command = getchar();
    while (getchar() != EOF) {}
    switch (command) {
    case 'P': {
        int fd = open(SECRET_PATH, O_RDONLY);
        if (fd >= 0 || errno != ENOENT)
            return 3;
        if (open("/etc/passwd", O_RDONLY) >= 0 || errno != ENOENT)
            return 4;
        if (socket(AF_INET, SOCK_STREAM, 0) >= 0 || errno != EPERM)
            return 5;
        if (socket(AF_UNIX, SOCK_STREAM, 0) >= 0 || errno != EPERM)
            return 6;
        if (open("/preview", O_WRONLY) >= 0)
            return 7;
        if (fork() >= 0 || errno != EPERM)
            return 8;
        puts("GPX/1 OK\nisolation verified");
        break;
    }
    case 'H': hang(); break;
    case 'X': __builtin_trap();
    case 'B': puts("broken"); break;
    case 'U': puts("GPX/1 OK\n\xff"); break;
    case 'C': puts("GPX/1 OK\n\033[31m"); break;
    case 'N': fwrite("GPX/1 OK\nA\0B", 1, 12, stdout); break;
    case 'L':
        puts("GPX/1 OK");
        for (int i = 0; i < 8192; i++)
            putchar('x');
        break;
    case 'F': puts("GPX/1 OK\nerror"); return 1;
    default: return 9;
    }
    return 0;
}
