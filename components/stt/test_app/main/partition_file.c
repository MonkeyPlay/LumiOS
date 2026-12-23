#include "partition_file.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include "esp_partition.h"
#include "esp_vfs.h"

static const esp_partition_t *s_partition;
static off_t s_position;

static int pf_open(const char *path, int flags, int mode)
{
    if (strcmp(path + 1, s_partition->label) != 0 || (flags & O_ACCMODE) != O_RDONLY) {
        errno = ENOENT;
        return -1;
    }
    s_position = 0;
    return 0;
}

static off_t pf_lseek(int fd, off_t offset, int whence)
{
    off_t base = whence == SEEK_CUR ? s_position : whence == SEEK_END ? (off_t)s_partition->size : 0;
    s_position = base + offset;
    return s_position;
}

static ssize_t pf_read(int fd, void *dst, size_t size)
{
    size_t left = s_partition->size - s_position;
    if (size > left) {
        size = left;
    }
    if (esp_partition_read(s_partition, s_position, dst, size) != ESP_OK) {
        errno = EIO;
        return -1;
    }
    s_position += size;
    return size;
}

static int pf_close(int fd)
{
    return 0;
}

esp_err_t partition_file_register(const char *label)
{
    static const esp_vfs_t vfs = {
        .flags = ESP_VFS_FLAG_DEFAULT,
        .open = pf_open,
        .lseek = pf_lseek,
        .read = pf_read,
        .close = pf_close,
    };
    s_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
    return s_partition ? esp_vfs_register("/part", &vfs, NULL) : ESP_ERR_NOT_FOUND;
}
