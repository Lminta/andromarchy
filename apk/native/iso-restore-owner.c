// Btrfs metadata is restored inside a single Android app UID.
int fchown(int fd, unsigned uid, unsigned gid) {
    return 0;
}

int fchownat(int fd, const char *path, unsigned uid, unsigned gid, int flags) {
    return 0;
}
