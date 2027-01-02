/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "file.h"
#include "message.h"

static char last[1024];

static void keep(const char *text)
{
    snprintf(last, sizeof(last), "%s", text);
}

int main(void)
{
    char path[] = "/tmp/test-file-XXXXXX";
    char text[8];
    char longer[700];
    size_t size = 0;
    char *data;
    int fd = mkstemp(path);
    FILE *file = fdopen(fd, "w");

    message_set_handler(keep);
    fputs("first line\nsecond\n", file);
    fclose(file);

    data = file_read(path, 18, &size);
    CHECK(data != NULL && size == 18 && memcmp(data, "first", 5) == 0);
    free(data);
    CHECK(last[0] == '\0');
    CHECK(file_read(path, 17, &size) == NULL);
    CHECK(strstr(last, "cannot read") != NULL);

    /* A longer line is cut */
    CHECK(file_read_line(text, sizeof(text), "%s", path) == 0);
    CHECK(strcmp(text, "first l") == 0);
    remove(path);
    CHECK(file_read_line(text, sizeof(text), "%s", path) < 0);

    CHECK(file_read(path, 100, &size) == NULL);
    CHECK(strstr(last, ": No such file or directory") != NULL);

    errno = EBUSY;
    message_errno("camera %d", 1);
    CHECK(strcmp(last, "camera 1: Device or resource busy") == 0);
    CHECK(errno == EBUSY);

    memset(longer, 'x', sizeof(longer) - 1);
    longer[sizeof(longer) - 1] = '\0';
    message_errno("%s", longer);
    CHECK(strlen(last) == 511);
    message_set_handler(NULL);
    return CHECK_RESULT();
}
