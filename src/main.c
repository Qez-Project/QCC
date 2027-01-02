/*
 * Copyright (c) 2026 Emir (QeZzhi) - Qez Project
 * File: main.c
 * Created: 2026-12-10 11:50
 */

// ============================================================
// main.c — точка входа в компилятор QCC
// Читает файл .q, компилирует, сохраняет в .qc или выводит в консоль.
// main.c — entry point of QCC compiler
// Reads .q file, compiles, saves to .qc or prints to console.
// ============================================================

#include <stdio.h>  // printf, fprintf, fopen, fread | printf, fprintf, fopen, fread
#include <stdlib.h> // free, atoi | free, atoi
#include <string.h> // strcmp | strcmp
#include <unistd.h> // access | access

#include "bytecode/bytecode.h"   // Bytecode, bytecode_dump, bytecode_free | Bytecode, bytecode_dump, bytecode_free
#include "bytecode/writer.h"     // bytecode_write_file | bytecode_write_file
#include "common/xalloc.h"       // xmalloc | xmalloc
#include "module/module.h"       // module_set_source_path | module source context
#include "qcc.h"                 // qcc_compile, QCC_VERSION | qcc_compile, QCC_VERSION

static char* resolve_executable_path(const char* argv0) { // Находит исполняемый файл даже при запуске его именем из PATH.
    if (strchr(argv0, '/')) return xstrdup(argv0); // Путь с / уже задаёт расположение executable.
    const char* path_environment = getenv("PATH"); // Получает каталоги поиска shell.
    if (!path_environment) return xstrdup(argv0); // Оставляет относительный вариант, если PATH не задан.
    const char* component = path_environment; // Начинает обход списка каталогов.
    while (1) { // Проверяет каждый каталог PATH до последнего компонента.
        const char* separator = strchr(component, ':'); // Находит конец текущего компонента.
        size_t directory_length = separator ? (size_t)(separator - component) : strlen(component); // Считает размер каталога.
        const char* directory = directory_length ? component : "."; // Пустой сегмент PATH означает текущий каталог.
        size_t actual_length = directory_length ? directory_length : 1; // Учитывает точку для пустого сегмента.
        size_t program_length = strlen(argv0); // Определяет место под имя программы.
        char* candidate = xmalloc(actual_length + program_length + 2); // Выделяет каталог, разделитель и имя.
        snprintf(candidate, actual_length + program_length + 2, "%.*s/%s",
                 (int)actual_length, directory, argv0); // Формирует возможный полный путь.
        if (access(candidate, X_OK) == 0) return candidate; // Возвращает первый исполняемый файл с таким именем.
        free(candidate); // Освобождает путь, если файл не найден в этом компоненте.
        if (!separator) break; // Завершает поиск после последнего элемента PATH.
        component = separator + 1; // Переходит к следующему каталогу.
    } // Завершает обход PATH.
    return xstrdup(argv0); // Сохраняет диагностически полезный исходный argv[0].
} // Завершает поиск расположения исполняемого файла.

static char* executable_directory(const char* executable_path) { // Выделяет dirname пути к qcc.
    const char* slash = strrchr(executable_path, '/'); // Находит последний разделитель пути.
    if (!slash) return xstrdup("."); // Имя без каталога означает текущую директорию.
    size_t length = slash == executable_path ? 1 : (size_t)(slash - executable_path); // Сохраняет корень как /.
    char* directory = xmalloc(length + 1); // Выделяет память для dirname и завершающего нуля.
    memcpy(directory, executable_path, length); // Копирует часть пути до имени программы.
    directory[length] = '\0'; // Завершает полученную строку.
    return directory; // Передаёт вызывающему владение dirname.
} // Завершает выделение каталога qcc.

// ------------------------------------------------------------
// print_usage — напечатать справку по использованию
// ------------------------------------------------------------
static void print_usage(const char* program) { // Справка | Usage
    printf("Qora compiler (QCC) %s\n\n", QCC_VERSION); // Версия | Version
    printf("usage: %s <file.q> [-o <output-name>]\n\n", program); // Использование | Usage
    printf("options:\n"); // Опции | Options
    printf("  -h, --help     show this help\n"); // Помощь | Help
    printf("      --version  show version\n"); // Версия | Version
    printf("  -o <name>      save bytecode as <name>.qc (binary)\n"); // Сохранить .qc-файл | Save .qc file
    printf("\nIf -o is not specified, bytecode is printed to console as text.\n"); // Если нет -o — вывод в консоль | If no -o — print to console
    printf("Exit code is 1 if the file contains errors.\n"); // Код выхода | Exit code
} // Завершаем вывод справки

// ------------------------------------------------------------
// read_file — прочитать файл целиком в строку
// Возвращает NULL при ошибке, иначе — строку (владение у вызывающего)
// ------------------------------------------------------------
static char* read_file(const char* path) { // Чтение файла | Read file
    FILE* file = fopen(path, "rb"); // Открываем файл на чтение | Open file for reading
    if (!file) return NULL; // Если не открылся — NULL | If failed — NULL

    if (fseek(file, 0, SEEK_END) != 0) { // Переходим в конец файла | Seek to end
        fclose(file); // Закрываем файл | Close file
        return NULL; // Ошибка | Error
    } // Завершаем проверку перемещения в конец

    long size = ftell(file); // Размер файла | File size
    if (size < 0) { // Если размер отрицательный | If size is negative
        fclose(file); // Закрываем файл | Close file
        return NULL; // Ошибка | Error
    } // Завершаем проверку размера
    rewind(file); // Возвращаемся в начало | Rewind to start

    char* buffer = xmalloc((size_t)size + 1); // Выделяем память под файл + '\0' | Allocate memory for file + '\0'
    size_t read = fread(buffer, 1, (size_t)size, file); // Читаем файл | Read file
    if (read != (size_t)size) { // Проверяем, что файл прочитан целиком
        free(buffer); // Освобождаем буфер неполного файла
        fclose(file); // Закрываем файл после ошибки чтения
        return NULL; // Не передаём компилятору обрезанный исходник
    } // Завершаем обработку неполного чтения
    buffer[read] = '\0'; // Завершаем строку | Terminate string

    fclose(file); // Закрываем файл | Close file
    return buffer; // Возвращаем содержимое | Return content
} // Завершаем чтение файла целиком

// ------------------------------------------------------------
// main — точка входа программы
// ------------------------------------------------------------
int main(int argc, char** argv) { // Главная функция | Main function
    if (argc < 2) { // Если нет аргументов | If no arguments
        print_usage(argv[0]); // Печатаем справку | Print usage
        return 2; // Код выхода 2 (неправильное использование) | Exit code 2 (misuse)
    } // Завершаем проверку отсутствия аргументов

    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) { // Если -h или --help | If -h or --help
        print_usage(argv[0]); // Печатаем справку | Print usage
        return 0; // Успех | Success
    } // Завершаем обработку запроса справки

    if (strcmp(argv[1], "--version") == 0) { // Если --version | If --version
        printf("qcc %s\n", QCC_VERSION); // Печатаем версию | Print version
        return 0; // Успех | Success
    } // Завершаем обработку запроса версии

    const char* path = argv[1]; // Путь к файлу | File path
    char* source = read_file(path); // Читаем файл | Read file
    if (!source) { // Если не прочитался | If failed to read
        fprintf(stderr, "error: cannot read file '%s'\n", path); // Ошибка | Error
        return 1; // Код выхода 1 | Exit code 1
    } // Завершаем проверку чтения исходника

    char* resolved_executable = resolve_executable_path(argv[0]); // Делает поиск стандартной библиотеки независимым от cwd.
    char* executable_dir = executable_directory(resolved_executable); // Находит каталог для bundled stdlib-кандидатов.
    module_set_stdlib_path(executable_dir); // Передаёт резолверу каталог qcc для поиска рядом с установкой.
    free(executable_dir); // Setter хранит собственную копию; временный dirname больше не нужен.
    free(resolved_executable); // Освобождает путь, выделенный для определения каталога.
    module_set_source_path(path); // Сохраняет поиск пользовательских модулей рядом с исходником.
    Bytecode* bc = qcc_compile(source); // Компилируем | Compile
    free(source); // Освобождаем исходник | Free source

    if (!bc) return 1; // Если ошибка компиляции — код 1 | If compile error — code 1

    // === НОВАЯ ЛОГИКА: Сохранение в файл или вывод в консоль ===
    // Если передан флаг -o (argc >= 4 и argv[2] == "-o")
    if (argc >= 4 && strcmp(argv[2], "-o") == 0) { // Проверяем запрос на сохранение в .qc-файл
        const char* requested_path = argv[3]; // Получаем запрошенный путь вывода
        size_t path_len = strlen(requested_path); // Вычисляем длину пути
        int has_qc_extension = path_len >= 3 &&
            strcmp(requested_path + path_len - 3, ".qc") == 0; // Проверяем наличие расширения .qc
        char* out_path = NULL; // Буфер для пути с добавленным расширением
        if (!has_qc_extension) {
            out_path = xmalloc(path_len + sizeof(".qc")); // Выделяем место для имени и расширения
            memcpy(out_path, requested_path, path_len); // Копируем заданное имя файла
            memcpy(out_path + path_len, ".qc", sizeof(".qc")); // Добавляем завершающее расширение .qc
        } // Завершаем ветку добавления расширения
        const char* final_path = has_qc_extension ? requested_path : out_path; // Выбираем итоговый путь

        // Сохраняем байткод в бинарный файл .qc
        if (bytecode_write_file(bc, final_path) == 0) { // Проверяем успешность записи бинарного файла
            printf("Compiled successfully: %s -> %s\n", path, final_path); // Сообщаем о успешной компиляции
        } else { // Обрабатываем ошибку записи бинарного файла
            fprintf(stderr, "error: cannot write to file '%s'\n", final_path); // Сообщаем об ошибке записи
            free(out_path); // Освобождаем сформированный путь
            bytecode_free(bc); // Освобождаем байт-код
            return 1; // Завершаем с кодом ошибки
        } // Завершаем ветку ошибки записи
        free(out_path); // Освобождаем буфер пути при успешной записи
    } else { // Выводим текстовый байт-код без флага -o
        // Если флага -o нет — выводим байткод в консоль (как раньше)
        bytecode_dump(bc); // Печатаем дизассемблированный байт-код
    } // Завершаем выбор способа вывода

    bytecode_free(bc); // Освобождаем байткод | Free bytecode
    return 0; // Успех | Success
} // Завершаем точку входа программы