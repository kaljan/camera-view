/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    buffer.c
 * @brief   Memory that the devices and the CPU share without copies
 */
#define _DEFAULT_SOURCE

#include "buffer.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "message.h"

#define HEAPS   "/dev/dma_heap"

/*
 * The heap with memory in one piece. Its name comes from the device tree, such
 * as linux,cma@8c0000000, or is "reserved" if the kernel chose the place.
 */
static int open_heap(void)
{
    DIR *directory = opendir(HEAPS);
    const struct dirent *entry;
    int fd = -1;

    while (directory != NULL && fd < 0
           && (entry = readdir(directory)) != NULL) {
        if (strstr(entry->d_name, "cma") != NULL
            || strcmp(entry->d_name, "reserved") == 0) {
            fd = openat(dirfd(directory), entry->d_name, O_RDWR | O_CLOEXEC);
        }
    }
    if (directory != NULL) {
        closedir(directory);
    }
    if (fd < 0) {
        message_error("Cannot open a heap for buffers in " HEAPS "");
    }
    return fd;
}

int buffer_allocate(struct buffer *buffer, size_t stride, int lines)
{
    struct dma_heap_allocation_data request = {
        .len = stride * (size_t)lines,
        .fd_flags = O_RDWR | O_CLOEXEC,
    };
    int heap = open_heap();
    void *data;
    int result;

    if (heap < 0) {
        return -1;
    }
    result = ioctl(heap, DMA_HEAP_IOCTL_ALLOC, &request);
    if (result < 0) {
        message_errno("Cannot allocate a buffer");
    }
    close(heap);
    if (result < 0) {
        return -1;
    }
    data = mmap(NULL, request.len, PROT_READ | PROT_WRITE, MAP_SHARED,
                (int)request.fd, 0);
    if (data == MAP_FAILED) {
        message_errno("Cannot map a buffer");
        close((int)request.fd);
        return -1;
    }
    *buffer = (struct buffer){
        .data = data,
        .size = request.len,
        .fd = (int)request.fd,
        .stride = stride,
    };
    return 0;
}

void buffer_free(struct buffer *buffer)
{
    if (buffer->data != NULL) {
        munmap(buffer->data, buffer->size);
        close(buffer->fd);
        buffer->data = NULL;
    }
}

static int synchronize(const struct buffer *buffer, uint64_t flags)
{
    struct dma_buf_sync sync = { .flags = flags | DMA_BUF_SYNC_RW };
    int result;

    if (buffer->fd < 0) {
        return 0;
    }
    do {
        result = ioctl(buffer->fd, DMA_BUF_IOCTL_SYNC, &sync);
    } while (result < 0 && (errno == EINTR || errno == EAGAIN));
    if (result < 0) {
        message_errno("Cannot synchronize a buffer");
    }
    return result;
}

int buffer_begin_cpu(const struct buffer *buffer)
{
    return synchronize(buffer, DMA_BUF_SYNC_START);
}

int buffer_end_cpu(const struct buffer *buffer)
{
    return synchronize(buffer, DMA_BUF_SYNC_END);
}

void buffer_paint_black(const struct buffer *picture, const struct area *area)
{
    uint8_t *luma = (uint8_t *)picture->data + area->x;
    uint8_t *chroma = luma + picture->uv_offset;

    for (int i = area->y; i < area->y + area->height; i++) {
        memset(luma + (size_t)i * picture->stride, 0,
               (size_t)area->width);
        if (i % 2 == 0) {
            memset(chroma + (size_t)i / 2 * picture->stride, 128,
                   (size_t)area->width);
        }
    }
}
