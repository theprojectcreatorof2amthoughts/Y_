#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_identifier_start(int ch) {
    return isalpha((unsigned char)ch) || ch == '_';
}

static int is_identifier_char(int ch) {
    return isalnum((unsigned char)ch) || ch == '_';
}

static char *library_name(const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t length = strlen(base);
    if (length <= 4 || strcmp(base + length - 4, ".hly") != 0) return NULL;
    length -= 4;
    if (!is_identifier_start((unsigned char)base[0])) return NULL;
    for (size_t i = 1; i < length; ++i)
        if (!is_identifier_char((unsigned char)base[i])) return NULL;
    char *name = malloc(length + 1);
    if (!name) return NULL;
    memcpy(name, base, length);
    name[length] = '\0';
    return name;
}

static int emit_source(FILE *output, const char *path, size_t index) {
    FILE *input = fopen(path, "rb");
    if (!input) {
        perror(path);
        return 0;
    }
    fprintf(output, "static const char y_library_%zu[] =\n    \"", index);
    int ch;
    while ((ch = fgetc(input)) != EOF) {
        switch (ch) {
            case '\n': fputs("\\n\"\n    \"", output); break;
            case '\r': fputs("\\r", output); break;
            case '\t': fputs("\\t", output); break;
            case '\\': fputs("\\\\", output); break;
            case '"': fputs("\\\"", output); break;
            default:
                if (ch >= 32 && ch <= 126) fputc(ch, output);
                else fprintf(output, "\\%03o", (unsigned char)ch);
                break;
        }
    }
    int okay = !ferror(input);
    fclose(input);
    fputs("\";\n", output);
    return okay;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s output.c library.hly [library.hly ...]\n", argv[0]);
        return 2;
    }
    FILE *output = fopen(argv[1], "w");
    if (!output) {
        perror(argv[1]);
        return 1;
    }
    fputs("#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <ctype.h>\n#include \"embedded_libraries.h\"\n\n", output);
    char **names = calloc((size_t)(argc - 2), sizeof(*names));
    if (!names) {
        fclose(output);
        return 1;
    }
    int okay = 1;
    for (int i = 2; i < argc; ++i) {
        names[i - 2] = library_name(argv[i]);
        if (!names[i - 2]) {
            fprintf(stderr, "%s: library filename must be a .hly file with an identifier name\n", argv[i]);
            okay = 0;
            break;
        }
        for (int prior = 2; prior < i; ++prior) {
            if (strcmp(names[prior - 2], names[i - 2]) == 0) {
                fprintf(stderr, "duplicate embedded library name: %s\n", names[i - 2]);
                okay = 0;
                break;
            }
        }
        if (!okay || !emit_source(output, argv[i], (size_t)(i - 2))) {
            okay = 0;
            break;
        }
        fputc('\n', output);
    }
    if (okay) {
        fputs("const char *y_embedded_library(const char *name) {\n", output);
        for (int i = 2; i < argc; ++i)
            fprintf(output, "    if (strcmp(name, \"%s\") == 0) return y_library_%d;\n", names[i - 2], i - 2);
        fputs("    static struct YExternalLibrary {\n        char *name;\n        char *source;\n        struct YExternalLibrary *next;\n    } *external = NULL;\n    for (struct YExternalLibrary *item = external; item; item = item->next)\n        if (strcmp(item->name, name) == 0) return item->source;\n    if (!name || !*name) return NULL;\n    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)\n        if (!isalnum(*p) && *p != '_') return NULL;\n    const char *directory = getenv(\"Y_INCLUDE_DIR\");\n    if (!directory || !*directory) directory = \"/usr/yinclude\";\n    size_t path_size = strlen(directory) + strlen(name) + sizeof(\"/.hly\");\n    char *path = malloc(path_size);\n    if (!path) return NULL;\n    snprintf(path, path_size, \"%s/%s.hly\", directory, name);\n    FILE *file = fopen(path, \"rb\");\n    free(path);\n    if (!file || fseek(file, 0, SEEK_END) != 0) { if (file) fclose(file); return NULL; }\n    long length = ftell(file);\n    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) { fclose(file); return NULL; }\n    char *source = malloc((size_t)length + 1);\n    struct YExternalLibrary *item = malloc(sizeof(*item));\n    char *key = malloc(strlen(name) + 1);\n    if (!source || !item || !key) {\n        free(source); free(item); free(key); fclose(file); return NULL;\n    }\n    size_t read_count = fread(source, 1, (size_t)length, file);\n    int read_error = ferror(file);\n    fclose(file);\n    if (read_error || read_count != (size_t)length) {\n        free(source); free(item); free(key); return NULL;\n    }\n    source[read_count] = '\\0';\n    strcpy(key, name);\n    item->name = key;\n    item->source = source;\n    item->next = external;\n    external = item;\n    return source;\\n}\\n", output);

    }
    for (int i = 0; i < argc - 2; ++i) free(names[i]);
    free(names);
    if (fclose(output) != 0) okay = 0;
    return okay ? 0 : 1;
}