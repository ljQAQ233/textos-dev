// realpath(3p)
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

char buf[PATH_MAX];

int main(int argc, char *argv[])
{
    if (argc != 2) return 1;
    char *res = realpath(argv[1], buf);
    if (!res)
        perror("rp3p");
    else
        puts(res);
    return 0;
}
