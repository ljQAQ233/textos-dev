#include <stdio.h>
#include <sys/mount.h>
#include <unistd.h>

#include "../util.h"

PROG_NAME("mount");

int usage()
{
    pusage("mount [-t fstype] device path");
    return 1;
}

int main(int argc, char const *argv[])
{
    if (argc <= 2) return usage();

    char *fstype = NULL;
    char opt;
    while ((opt = getopt(argc, (char **)argv, "t:")) != -1) {
        switch (opt) {
        case 't':
            fstype = optarg;
            break;
        case 'h':
        default: /* ? */
            return usage();
        }
    }

    if (optind + 2 > argc) {
        fprintf(stderr, "arguments expected after options\n");
        return usage();
    }

    char *src = (char *)argv[optind];
    char *dst = (char *)argv[optind + 1];
    if (mount(src, dst, fstype, 0, 0) < 0) {
        error();
        return 1;
    }
    return 0;
}
