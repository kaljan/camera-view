/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "file.h"

int main(void)
{
    char path[] = "/tmp/test-file-XXXXXX";
    char text[8];
    FILE *file = fdopen(mkstemp(path), "w");

    fputs("first line\nsecond\n", file);
    fclose(file);

    /* A longer line is cut */
    CHECK(file_read_line(text, sizeof(text), "%s", path) == 0);
    CHECK(strcmp(text, "first l") == 0);
    remove(path);
    CHECK(file_read_line(text, sizeof(text), "%s", path) < 0);
    return CHECK_RESULT();
}
