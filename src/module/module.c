#include "module.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../common/xalloc.h"
#include "../lexer/lexer.h"
#include "../parser/parser.h"

typedef struct ModuleCacheEntry {
    char* name;
    BlockNode* ast;
    struct ModuleCacheEntry* next;
} ModuleCacheEntry;

static char* source_directory;
static char* executable_directory;
static ModuleCacheEntry* module_cache;

static char* directory_from_path(const char* path) {
    const char* slash = strrchr(path, '/');
    if (!slash) return xstrdup(".");
    size_t length = slash == path ? 1 : (size_t)(slash - path);
    char* directory = xmalloc(length + 1);
    memcpy(directory, path, length);
    directory[length] = '\0';
    return directory;
}

void module_set_source_path(const char* source_path) {
    free(source_directory);
    source_directory = source_path ? directory_from_path(source_path) : NULL;
}

void module_set_stdlib_path(const char* path) {
    free(executable_directory);
    executable_directory = path ? xstrdup(path) : NULL;
}

static int valid_module_name(const char* name) {
    if (!name || !(isalpha((unsigned char)name[0]) || name[0] == '_')) return 0;
    for (const unsigned char* character = (const unsigned char*)name + 1;
         *character; character++) {
        if (!isalnum(*character) && *character != '_') return 0;
    }
    return 1;
}

static char* make_module_path(const char* directory, const char* name) {
    size_t directory_length = strlen(directory);
    size_t name_length = strlen(name);
    int has_separator = directory_length > 0 && directory[directory_length - 1] == '/';
    size_t path_length = directory_length + (has_separator ? 0 : 1) +
                         name_length + sizeof(".q");
    char* path = xmalloc(path_length);
    snprintf(path, path_length, "%s%s%s.q", directory,
             has_separator ? "" : "/", name);
    return path;
}

static char* make_stdlib_module_path(const char* directory, const char* name) {
    size_t directory_length = strlen(directory);
    int has_separator = directory_length > 0 && directory[directory_length - 1] == '/';
    size_t path_length = directory_length + (has_separator ? 0 : 1) +
                         strlen("stdlib/") + strlen(name) + sizeof(".q");
    char* path = xmalloc(path_length);
    snprintf(path, path_length, "%s%sstdlib/%s.q", directory,
             has_separator ? "" : "/", name);
    return path;
}

static char* find_module_in_directory(const char* directory, const char* name) {
    char* path = make_module_path(directory, name);
    if (access(path, R_OK) == 0) return path;
    free(path);
    return NULL;
}

static char* parent_directory(const char* directory) {
    if (strcmp(directory, ".") == 0 || strcmp(directory, "/") == 0) return NULL;
    const char* slash = strrchr(directory, '/');
    if (!slash) return xstrdup(".");
    size_t length = slash == directory ? 1 : (size_t)(slash - directory);
    char* parent = xmalloc(length + 1);
    memcpy(parent, directory, length);
    parent[length] = '\0';
    return parent;
}

char* module_find(const char* name) {
    if (!valid_module_name(name)) return NULL;

    const char* environment_path = getenv("QORA_STDLIB");
    char* path = NULL;
    if (environment_path && environment_path[0] != '\0') {
        path = find_module_in_directory(environment_path, name);
        if (path) return path;
    }

    path = find_module_in_directory("/usr/local/lib/qora", name);
    if (path) return path;

    if (executable_directory) {
        char* executable_parent = parent_directory(executable_directory);
        if (executable_parent) {
            path = make_stdlib_module_path(executable_parent, name);
            free(executable_parent);
            if (access(path, R_OK) == 0) return path;
            free(path);
        }

        path = make_stdlib_module_path(executable_directory, name);
        if (access(path, R_OK) == 0) return path;
        free(path);
    }

    path = find_module_in_directory("./stdlib", name);
    if (path) return path;

    char* source_parent = source_directory ? xstrdup(source_directory) : NULL;
    while (source_parent) {
        path = make_stdlib_module_path(source_parent, name);
        if (access(path, R_OK) == 0) {
            free(source_parent);
            return path;
        }
        free(path);
        char* parent = parent_directory(source_parent);
        free(source_parent);
        source_parent = parent;
    }

    if (source_directory) {
        path = find_module_in_directory(source_directory, name);
        if (path) return path;
    }
    return NULL;
}

static char* read_module_file(const char* path) {
    FILE* file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }

    long file_size = ftell(file);
    if (file_size < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }

    char* source = xmalloc((size_t)file_size + 1);
    size_t bytes_read = fread(source, 1, (size_t)file_size, file);
    int read_error = ferror(file);
    int close_error = fclose(file);
    if (bytes_read != (size_t)file_size || read_error || close_error != 0) {
        free(source);
        return NULL;
    }
    source[bytes_read] = '\0';
    return source;
}

static ModuleCacheEntry* find_cached_module(const char* name) {
    for (ModuleCacheEntry* entry = module_cache; entry; entry = entry->next) {
        if (strcmp(entry->name, name) == 0) return entry;
    }
    return NULL;
}

BlockNode* module_load(const char* name) {
    if (!valid_module_name(name)) {
        fprintf(stderr, "error: invalid module name\n");
        return NULL;
    }

    ModuleCacheEntry* cached = find_cached_module(name);
    if (cached) return cached->ast;

    char* path = module_find(name);
    if (!path) {
        fprintf(stderr, "error: module '%s' was not found\n", name);
        return NULL;
    }

    char* source = read_module_file(path);
    if (!source) {
        fprintf(stderr, "error: cannot read module '%s' from '%s'\n", name, path);
        free(path);
        return NULL;
    }

    Lexer* lexer = lexer_create(source);
    int token_count = 0;
    Token* tokens = lexer_tokenize(lexer, &token_count);
    Parser* parser = parser_create(tokens, token_count);
    BlockNode* ast = lexer->had_error ? NULL : parser_parse_module(parser);
    if (!ast && !lexer->had_error) {
        fprintf(stderr, "error: failed to parse module '%s'\n", name);
    }

    parser_destroy(parser);
    tokens_free(tokens, token_count);
    lexer_destroy(lexer);
    free(source);
    free(path);

    if (!ast) return NULL;

    ModuleCacheEntry* entry = xmalloc(sizeof(ModuleCacheEntry));
    entry->name = xstrdup(name);
    entry->ast = ast;
    entry->next = module_cache;
    module_cache = entry;
    return ast;
}

void module_clear_cache(void) {
    while (module_cache) {
        ModuleCacheEntry* entry = module_cache;
        module_cache = entry->next;
        ast_free((ASTNode*)entry->ast);
        free(entry->name);
        free(entry);
    }
    free(source_directory);
    source_directory = NULL;
    free(executable_directory);
    executable_directory = NULL;
}
