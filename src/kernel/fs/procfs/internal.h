/*
 * ([pid] << 32) | [IFLAG_FD] | [fd number]
 */
#define ISHIFT_PID 32
#define IMASK_LOW  ((1ull << ISHIFT_PID) - 1)
#define IFLAG_FD   (1 << 31)
#define IMASK_FD   (IFLAG_FD - 1)

#define IRALL (S_IRUSR | S_IRGRP | S_IROTH)
#define IWALL (S_IWUSR | S_IWGRP | S_IWOTH)
#define IXALL (S_IXUSR | S_IXGRP | S_IXOTH)

//
#define goto_if(cond, label)  \
    do {                      \
        if (cond) goto label; \
    } while (0)
