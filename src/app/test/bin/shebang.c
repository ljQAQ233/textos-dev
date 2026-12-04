#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

// [0, DEPTH_TEST_MAX)
#define DEPTH_TEST_MAX 64
#define PREFIX         "/tmp/test-shebang-"

char curr[256];
char prev[256];

// 2 -> 1 -> 0
void gen(char *interp)
{
    strcpy(prev, interp);
    for (int level = 0; level < DEPTH_TEST_MAX; level++) {
        snprintf(curr, sizeof(curr), PREFIX "%d", level);
        int fd = open(curr, O_WRONLY | O_CREAT | O_TRUNC, 0777);
        assert(fd >= 0);
        dprintf(fd, "#!%s\n", prev);
        dprintf(fd, "this is script %d\n", level);
        close(fd);
        strcpy(prev, curr);
    }
}

void del()
{
    for (int level = 0; level < DEPTH_TEST_MAX; level++) {
        snprintf(curr, sizeof(curr), PREFIX "%d", level);
        remove(curr);
    }
}

char buf[4096];

int check(int level)
{
    snprintf(curr, sizeof(curr), PREFIX "%d 2>&1", level);
    FILE *f = popen(curr, "r");
    if (!f) return 0;
    while (fread(buf, 1, sizeof(buf), f) > 0)
        ;
    int status = pclose(f);
    if (status == -1) return 0;
    int ret = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    printf("check %s = %s\n", curr, ret ? "success" : "fail");
    return ret;
}

void search()
{
    int l = 0, r = DEPTH_TEST_MAX - 1;
    int ans = -1;
    while (l <= r) {
        int mid = (l + r) / 2;
        if (check(mid))
            l = mid + 1, ans = mid;
        else
            r = mid - 1;
    }
    printf("max depth = %d\n", ans);
}

int main(int argc, char *argv[])
{
    if (argc >= 2 && argv[1][0] == '+') return gen(argv[0]), 0;
    if (argc >= 2 && argv[1][0] == '-') return del(), 0;
    if (argc >= 2 && argv[1][0] == '?') return search(), 0;
    printf("%d argument(s) accepted\n", argc);
    for (int i = 0; i < argc; i++)
        puts(argv[i]);
    return 0;
}
