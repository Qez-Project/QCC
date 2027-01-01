#ifndef QCC_MODULE_H
#define QCC_MODULE_H

#include "../ast/ast.h"

/* Sets the source file used to find sibling modules; the path is copied. */
void module_set_source_path(const char* source_path);

/* Sets the executable directory used to find a bundled stdlib; the path is copied. */
void module_set_stdlib_path(const char* executable_directory);

/* Returns an allocated path, or NULL if the module cannot be found. */
char* module_find(const char* name);

/* Loads and parses a module. The returned AST is owned by the module cache. */
BlockNode* module_load(const char* name);

/* Frees cached module ASTs and the configured source directory. */
void module_clear_cache(void);

#endif
