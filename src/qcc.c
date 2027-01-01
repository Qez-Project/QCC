/*
 * Copyright (c) 2026 Emir (QeZzhi) - Qez Project
 * File: qcc.c
 * Created: 2026-12-10 11:30
 */

// ============================================================
// qcc.c — главная функция компилятора QCC
// Собирает всю цепочку: лексер → парсер → codegen.
// qcc.c — main function of QCC compiler
// Assembles the whole pipeline: lexer → parser → codegen.
// ============================================================

#include "qcc.h" // Подключение заголовка QCC | Connecting QCC header

#include <stdlib.h> // free | free

#include "ast/ast.h" // ASTNode, FunctionNode, ImportNode | AST definitions
#include "codegen/codegen.h" // codegen_generate | codegen_generate
#include "common/xalloc.h" // xrealloc | xrealloc
#include "lexer/lexer.h"     // lexer_create, lexer_tokenize, lexer_destroy | lexer_create, lexer_tokenize, lexer_destroy
#include "module/module.h" // module_load, module_clear_cache | module resolver
#include "parser/parser.h"   // parser_create, parser_parse, parser_destroy | parser_create, parser_parse, parser_destroy

typedef struct { // Хранит уникальные AST модулей, которые нужно проверить и скомпилировать вместе с программой.
    BlockNode** items; // Содержит указатели на AST; владение ими остаётся у кэша module.c.
    int count; // Показывает число уже добавленных модулей.
    int capacity; // Хранит размер выделенного массива указателей.
} ModuleList; // Завершает список загруженных модулей.

static int module_list_add(ModuleList* modules, BlockNode* module) { // Добавляет модуль, не дублируя AST из повторных import.
    for (int i = 0; i < modules->count; i++) { // Сверяет новый AST со всеми уже зарегистрированными.
        if (modules->items[i] == module) return 1; // Повторная ссылка означает, что модуль уже учтён.
    } // Завершает проверку повторной загрузки.
    if (modules->count == modules->capacity) { // Проверяет, требуется ли увеличить массив указателей.
        modules->capacity = modules->capacity ? modules->capacity * 2 : 4; // Создаёт начальную ёмкость или удваивает текущую.
        modules->items = xrealloc(modules->items,
                                  sizeof(BlockNode*) * (size_t)modules->capacity); // Сохраняет прежние элементы при расширении.
    } // Завершает проверку и расширение массива.
    modules->items[modules->count++] = module; // Добавляет AST и увеличивает число уникальных модулей.
    return 1; // Подтверждает, что ссылка на модуль сохранена.
} // Завершает регистрацию AST модуля.

static int load_leading_imports(const Token* tokens, int token_count,
                                ModuleList* modules) { // Предварительно загружает импорты перед семантической проверкой парсера.
    int position = 0; // Начинает просмотр с первого токена программы.
    while (position + 2 < token_count &&
           tokens[position].type == TOK_IMPORT) { // Обходит только начальную последовательность import верхнего уровня.
        if (tokens[position + 1].type != TOK_IDENT ||
            tokens[position + 2].type != TOK_SEMICOLON) { // Не маскирует неверный синтаксис: его сообщит парсер.
            break; // Передаёт некорректную директиву штатной диагностике парсера.
        } // Завершает предварительную проверку формы import.
        BlockNode* module = module_load(tokens[position + 1].value); // Загружает модуль, чтобы получить его сигнатуры функций.
        if (!module || !module_list_add(modules, module)) return 0; // Прекращает компиляцию при ошибке резолвера.
        position += 3; // Пропускает токены import, имени и завершающей точки с запятой.
    } // Завершает предварительный проход по импортам.
    return 1; // Сообщает, что все корректно распознанные импорты загружены.
} // Завершает предварительную загрузку модулей.

static int collect_imports_from_ast(const BlockNode* ast, ModuleList* modules) { // Сверяет импорты из разобранного AST с кэшем резолвера.
    for (int i = 0; i < ast->count; i++) { // Обходит только узлы корневого блока программы.
        ASTNode* node = ast->statements[i]; // Получает очередное объявление или директиву.
        if (node->type != NODE_IMPORT) continue; // Пропускает функции и оставляет только импорты.
        ImportNode* import = (ImportNode*)node; // Читает скопированное AST имя модуля.
        BlockNode* module = module_load(import->name); // Подтверждает загрузку; предварительный вызов обычно даёт кэшированный AST.
        if (!module || !module_list_add(modules, module)) return 0; // Возвращает ошибку, если модуль недоступен.
    } // Завершает проверку всех корневых импортов.
    return 1; // Подтверждает, что каждый импорт разрешён и учтён.
} // Завершает сбор импортов из AST.

static BlockNode* combine_module_functions(const ModuleList* modules,
                                           const BlockNode* program) { // Строит временный корневой список для существующего codegen.
    BlockNode* combined = ast_block_create(); // Создаёт контейнер, который codegen ожидает как список функций.
    for (int i = 0; i < modules->count; i++) { // Добавляет определения каждого подключённого модуля.
        BlockNode* module = modules->items[i]; // Получает кэшированный AST текущего модуля.
        for (int j = 0; j < module->count; j++) { // Просматривает корневые узлы AST модуля.
            ASTNode* node = module->statements[j]; // Получает очередной импорт или функцию.
            if (node->type == NODE_FUNC_DECL) ast_block_add(combined, node); // Добавляет функцию, пропуская директивы import.
        } // Завершает обработку узлов текущего модуля.
    } // Завершает сбор функций модулей.
    for (int i = 0; i < program->count; i++) { // Затем добавляет определения основного файла.
        ASTNode* node = program->statements[i]; // Получает очередной узел корневого AST программы.
        if (node->type == NODE_FUNC_DECL) ast_block_add(combined, node); // Не передаёт NODE_IMPORT в codegen.
    } // Завершает сбор функций программы.
    return combined; // Возвращает контейнер с заимствованными узлами; дочерние AST остаются у исходных владельцев.
} // Завершает построение объединённого списка функций.

// ------------------------------------------------------------
// qcc_compile — скомпилировать исходник Qora в байт-код
// Принимает строку с исходником, возвращает байт-код или NULL
// ------------------------------------------------------------
Bytecode* qcc_compile(const char* source) { // Компиляция | Compile
    ModuleList modules = {NULL, 0, 0}; // Сохраняет AST импортов для семантики и codegen.
    Lexer* lexer = lexer_create(source); // Создаём лексер | Create lexer

    int token_count = 0; // Количество токенов (заполнит лексер) | Token count (filled by lexer)
    Token* tokens = lexer_tokenize(lexer, &token_count); // Токенизируем исходник | Tokenize source

    if (lexer->had_error) { // Если лексер нашёл ошибку | If lexer found an error
        tokens_free(tokens, token_count); // Освобождаем токены | Free tokens
        lexer_destroy(lexer); // Освобождаем лексер | Free lexer
        module_clear_cache(); // Не оставляем загрузки между независимыми компиляциями.
        return NULL; // Возвращаем NULL | Return NULL
    } // Конец ветки обработки лексической ошибки

    if (!load_leading_imports(tokens, token_count, &modules)) { // Загружает функции до проверки вызовов парсером.
        tokens_free(tokens, token_count); // Освобождает токены при несуществующем/ошибочном модуле.
        lexer_destroy(lexer); // Освобождает лексер после отказа.
        free(modules.items); // Освобождает только массив ссылок, AST принадлежат кэшу.
        module_clear_cache(); // Освобождает AST модулей, загруженные в этой компиляции.
        return NULL; // Прерывает компиляцию с явной ошибкой module_load.
    } // Завершает предварительную загрузку импортов.

    Parser* parser = parser_create(tokens, token_count); // Создаём парсер | Create parser
    int signatures_valid = 1; // Отмечает, удалось ли зарегистрировать экспорты модулей.
    for (int i = 0; i < modules.count; i++) { // Подготавливает сигнатуры перед разбором вызовов main.q.
        if (!parser_register_module_functions(parser, modules.items[i])) { // Делает функции модулей известными проверке типов.
            signatures_valid = 0; // Сохраняет ошибку регистрации до очистки.
            break; // Не продолжает анализ с неоднозначными экспортами.
        } // Завершает регистрацию текущего модуля.
    } // Завершает регистрацию импортированных сигнатур.
    BlockNode* ast = signatures_valid ? parser_parse(parser) : NULL; // Разбирает основную программу после регистрации.
    if (ast && !collect_imports_from_ast(ast, &modules)) { // Проверяет импорты именно из верхнеуровневых AST-узлов.
        ast_free((ASTNode*)ast); // Освобождает разобранную программу при ошибке загрузки.
        ast = NULL; // Не передаёт ошибочную программу в codegen.
    } // Завершает проверку корневых импортов.

    BlockNode* codegen_ast = ast; // Без импортов сохраняет прежний прямой путь в codegen.
    int codegen_ast_is_borrowed = 0; // Отличает временный контейнер от AST, которым владеет программа.
    if (ast && modules.count > 0) { // Объединяет импортированные определения без изменения codegen.
        codegen_ast = combine_module_functions(&modules, ast); // Передаёт codegen один список функций.
        codegen_ast_is_borrowed = 1; // Его дочерние узлы принадлежат исходным AST.
    } // Завершает сборку объединённого списка.
    Bytecode* bc = ast ? codegen_generate(codegen_ast) : NULL; // Генерирует байт-код для основной и импортированных функций.

    /* AST хранит собственные копии строк, поэтому токены и лексер
       можно освобождать сразу после разбора. */
    // AST stores its own copies of strings, so tokens and lexer
    // can be freed right after parsing.
    if (codegen_ast_is_borrowed) { // Контейнер содержит ссылки и не должен освобождать функции.
        free(codegen_ast->statements); // Освобождает только собственный массив указателей.
        free(codegen_ast); // Освобождает временный контейнер, сохраняя исходные AST.
    } // Завершает очистку временного контейнера.
    ast_free((ASTNode*)ast); // Освобождаем AST | Free AST
    parser_destroy(parser); // Освобождаем парсер | Free parser
    tokens_free(tokens, token_count); // Освобождаем токены | Free tokens
    lexer_destroy(lexer); // Освобождаем лексер | Free lexer
    free(modules.items); // Освобождает массив ссылок на AST модулей.
    module_clear_cache(); // Освобождает кэш AST после завершения генерации.

    return bc; // Возвращаем байт-код | Return bytecode
} // Конец компиляции исходника