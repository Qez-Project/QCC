#include "module.h" // Объявляет интерфейс поиска и загрузки модулей.

#include <ctype.h> // Проверяет допустимые символы имени модуля.
#include <stdio.h> // Читает исходники и сообщает ошибки загрузки.
#include <stdlib.h> // Освобождает строки и записи кэша.
#include <string.h> // Обрабатывает имена и пути модулей.
#include <unistd.h> // Проверяет доступность файлов через access.

#include "../common/xalloc.h" // Использует проверяемые функции выделения памяти.
#include "../lexer/lexer.h" // Преобразует исходный текст модуля в токены.
#include "../parser/parser.h" // Строит AST библиотечного модуля.

typedef struct ModuleCacheEntry { // Представляет один уже загруженный модуль в связанном списке кэша.
    char* name; // Хранит копию имени для поиска повторных импортов.
    BlockNode* ast; // Хранит AST, которым владеет кэш модулей.
    struct ModuleCacheEntry* next; // Связывает запись со следующим кэшированным модулем.
} ModuleCacheEntry; // Завершает описание записи кэша.

static char* source_directory; // Запоминает каталог исходного файла для локального поиска модулей.
static char* executable_directory; // Запоминает каталог qcc для поиска установленной стандартной библиотеки.
static ModuleCacheEntry* module_cache; // Указывает на первый модуль, уже разобранный в текущем процессе.

static char* directory_from_path(const char* path) { // Выделяет dirname из пути исходного файла.
    const char* slash = strrchr(path, '/'); // Находит последний разделитель каталога.
    if (!slash) return xstrdup("."); // Путь без каталога относится к текущей директории.
    size_t length = slash == path ? 1 : (size_t)(slash - path); // Сохраняет корневой каталог как одиночный слэш.
    char* directory = xmalloc(length + 1); // Выделяет память для каталога и завершающего нуля.
    memcpy(directory, path, length); // Копирует часть пути до имени файла.
    directory[length] = '\0'; // Завершает строку каталога.
    return directory; // Передаёт вызывающему владение выделенной строкой.
} // Завершает выделение dirname.

void module_set_source_path(const char* source_path) { // Обновляет контекст каталога пользовательского исходника.
    free(source_directory); // Освобождает предыдущий каталог, чтобы не оставлять утечку при повторной компиляции.
    source_directory = source_path ? directory_from_path(source_path) : NULL; // Хранит собственный dirname или сбрасывает контекст.
} // Завершает установку пути исходного файла.

void module_set_stdlib_path(const char* path) { // Обновляет каталог исполняемого файла для поиска bundled stdlib.
    free(executable_directory); // Освобождает ранее сохранённый путь.
    executable_directory = path ? xstrdup(path) : NULL; // Копирует каталог, чтобы не зависеть от времени жизни аргумента.
} // Завершает настройку каталога стандартной библиотеки.

static int valid_module_name(const char* name) { // Проверяет имя до построения пути, исключая traversal и некорректные символы.
    if (!name || !(isalpha((unsigned char)name[0]) || name[0] == '_')) return 0; // Требует букву или подчёркивание в начале.
    for (const unsigned char* character = (const unsigned char*)name + 1;
         *character; character++) { // Проверяет каждый символ после первого.
        if (!isalnum(*character) && *character != '_') return 0; // Разрешает только буквы, цифры и подчёркивания.
    } // Завершает обход имени.
    return 1; // Подтверждает, что имя является допустимым идентификатором.
} // Завершает проверку имени модуля.

static char* make_module_path(const char* directory, const char* name) { // Строит путь directory/name.q с учётом уже имеющегося слэша.
    size_t directory_length = strlen(directory); // Измеряет каталог для расчёта буфера.
    size_t name_length = strlen(name); // Измеряет имя для расчёта буфера.
    int has_separator = directory_length > 0 && directory[directory_length - 1] == '/'; // Не добавляет лишний разделитель.
    size_t path_length = directory_length + (has_separator ? 0 : 1) +
                         name_length + sizeof(".q"); // Резервирует память также для суффикса и завершающего нуля.
    char* path = xmalloc(path_length); // Выделяет буфер будущего пути.
    snprintf(path, path_length, "%s%s%s.q", directory,
             has_separator ? "" : "/", name); // Собирает каталог, имя модуля и расширение.
    return path; // Передаёт вызывающему владение построенным путём.
} // Завершает построение пути модуля.

static char* make_stdlib_module_path(const char* directory, const char* name) { // Строит путь directory/stdlib/name.q для layout установки.
    size_t directory_length = strlen(directory); // Измеряет базовый каталог.
    int has_separator = directory_length > 0 && directory[directory_length - 1] == '/'; // Определяет необходимость разделителя.
    size_t path_length = directory_length + (has_separator ? 0 : 1) +
                         strlen("stdlib/") + strlen(name) + sizeof(".q"); // Считает объём с подкаталогом, именем и нулём.
    char* path = xmalloc(path_length); // Выделяет место под сформированный путь.
    snprintf(path, path_length, "%s%sstdlib/%s.q", directory,
             has_separator ? "" : "/", name); // Собирает путь к модулю в подкаталоге stdlib.
    return path; // Возвращает владение выделенной строкой.
} // Завершает построение пути стандартного модуля.

static char* find_module_in_directory(const char* directory, const char* name) { // Ищет name.q непосредственно в указанном каталоге.
    char* path = make_module_path(directory, name); // Формирует кандидат для проверки.
    if (access(path, R_OK) == 0) return path; // Возвращает путь, если файл существует и доступен для чтения.
    free(path); // Освобождает путь-кандидат, если он не найден.
    return NULL; // Сообщает вызывающему коду, что в этом каталоге файла нет.
} // Завершает поиск в одном каталоге.

static char* parent_directory(const char* directory) { // Возвращает dirname текущего каталога для подъёма по дереву проекта.
    if (strcmp(directory, ".") == 0 || strcmp(directory, "/") == 0) return NULL; // Останавливается на относительном и файловом корне.
    const char* slash = strrchr(directory, '/'); // Находит границу между родителем и последним компонентом.
    if (!slash) return xstrdup("."); // Для одиночного имени родителем считается текущая директория.
    size_t length = slash == directory ? 1 : (size_t)(slash - directory); // Не обрезает корневой слэш у /name.
    char* parent = xmalloc(length + 1); // Выделяет строку родительского каталога.
    memcpy(parent, directory, length); // Копирует родительский префикс.
    parent[length] = '\0'; // Завершает скопированный путь.
    return parent; // Передаёт вызывающему владение родительским каталогом.
} // Завершает получение родительского каталога.

char* module_find(const char* name) { // Находит модуль по заданному приоритету каталогов и возвращает выделенный путь.
    if (!valid_module_name(name)) return NULL; // Отклоняет неверное имя до обращения к файловой системе.

    const char* environment_path = getenv("QORA_STDLIB"); // Получает пользовательскую настройку каталога стандартных модулей.
    char* path = NULL; // Повторно использует указатель для каждого кандидата пути.
    if (environment_path && environment_path[0] != '\0') { // Применяет переменную окружения только при непустом значении.
        path = find_module_in_directory(environment_path, name); // Сначала проверяет каталог, заданный пользователем.
        if (path) return path; // Сохраняет максимальный приоритет QORA_STDLIB.
    } // Завершает поиск через переменную окружения.

    path = find_module_in_directory("/usr/local/lib/qora", name); // Проверяет системную установку стандартных библиотек.
    if (path) return path; // Возвращает установленную версию раньше локальных копий.

    if (executable_directory) { // Ищет библиотеки, поставленные вместе с исполняемым файлом qcc.
        char* executable_parent = parent_directory(executable_directory); // Получает корень установки для bin/../stdlib.
        if (executable_parent) { // Учитывает случай, когда каталог qcc имеет родителя.
            path = make_stdlib_module_path(executable_parent, name); // Строит кандидат ../stdlib/<name>.q.
            free(executable_parent); // Освобождает временный родительский путь после сборки кандидата.
            if (access(path, R_OK) == 0) return path; // При успехе сохраняет владение найденным путём за вызывающим кодом.
            free(path); // Освобождает ненайденный кандидат.
        } // Завершает проверку stdlib рядом с корнем установки.

        path = make_stdlib_module_path(executable_directory, name); // Проверяет каталог stdlib непосредственно рядом с qcc.
        if (access(path, R_OK) == 0) return path; // Возвращает модуль при bundled layout.
        free(path); // Освобождает кандидат, если bundled модуль отсутствует.
    } // Завершает поиск рядом с исполняемым файлом.

    path = find_module_in_directory("./stdlib", name); // Оставляет локальную папку stdlib как cwd fallback.
    if (path) return path; // Возвращает найденную локальную библиотеку.

    char* source_parent = source_directory ? xstrdup(source_directory) : NULL; // Готовит дополнительный поиск в проекте исходного файла.
    while (source_parent) { // Поднимается от каталога исходника к корню.
        path = make_stdlib_module_path(source_parent, name); // Проверяет stdlib в текущем каталоге дерева.
        if (access(path, R_OK) == 0) { // Останавливается, когда найден читаемый файл модуля.
            free(source_parent); // Освобождает временный каталог поиска.
            return path; // Возвращает путь найденного модуля.
        } // Завершает обработку найденного файла.
        free(path); // Удаляет путь-кандидат, который не существует или недоступен.
        char* parent = parent_directory(source_parent); // Вычисляет следующий каталог для поиска.
        free(source_parent); // Освобождает текущую позицию обхода.
        source_parent = parent; // Продолжает поиск на уровень выше.
    } // Завершает дополнительный обход дерева исходного файла.

    if (source_directory) { // Проверяет также файл модуля непосредственно рядом с исходником.
        path = find_module_in_directory(source_directory, name); // Строит и проверяет соседний путь <name>.q.
        if (path) return path; // Возвращает пользовательский модуль при успехе.
    } // Завершает поиск рядом с исходным файлом.
    return NULL; // Сигнализирует, что ни один разрешённый каталог не содержит модуль.
} // Завершает поиск модуля по всем путям.

static char* read_module_file(const char* path) { // Читает исходник модуля целиком и возвращает принадлежащий вызывающему буфер.
    FILE* file = fopen(path, "rb"); // Открывает Qora-файл без преобразования переводов строк.
    if (!file) return NULL; // Передаёт вызывающей функции ошибку открытия.
    if (fseek(file, 0, SEEK_END) != 0) { // Переходит в конец, чтобы узнать точный размер.
        fclose(file); // Закрывает файл перед возвратом при ошибке перемещения.
        return NULL; // Не продолжает чтение с неизвестным размером.
    } // Завершает проверку позиционирования в конец.

    long file_size = ftell(file); // Получает длину файла в байтах.
    if (file_size < 0 || fseek(file, 0, SEEK_SET) != 0) { // Проверяет размер и возможность вернуться к началу.
        fclose(file); // Закрывает файл при ошибке измерения или перемотки.
        return NULL; // Не отдаёт неполный или некорректный источник.
    } // Завершает проверку исходной позиции.

    char* source = xmalloc((size_t)file_size + 1); // Резервирует место для файла и завершающего нуля.
    size_t bytes_read = fread(source, 1, (size_t)file_size, file); // Читает ожидаемое количество байтов.
    int read_error = ferror(file); // Проверяет ошибку потока, даже если длина совпала.
    int close_error = fclose(file); // Закрывает файл и учитывает ошибку закрытия.
    if (bytes_read != (size_t)file_size || read_error || close_error != 0) { // Отвергает неполное или неуспешное чтение.
        free(source); // Освобождает частичный буфер.
        return NULL; // Не передаёт лексеру обрезанный исходник.
    } // Завершает обработку ошибок чтения.
    source[bytes_read] = '\0'; // Превращает байтовый буфер в строку для лексера.
    return source; // Передаёт вызывающему владение прочитанным текстом.
} // Завершает чтение исходника модуля.

static ModuleCacheEntry* find_cached_module(const char* name) { // Ищет запись кэша по имени импортируемого модуля.
    for (ModuleCacheEntry* entry = module_cache; entry; entry = entry->next) { // Обходит связанный список загруженных модулей.
        if (strcmp(entry->name, name) == 0) return entry; // Возвращает запись, совпавшую по имени.
    } // Завершает обход кэша.
    return NULL; // Сообщает, что модуль ещё не загружался.
} // Завершает поиск кэшированной записи.

BlockNode* module_load(const char* name) { // Загружает и разбирает модуль, используя кэш для повторных импортов.
    if (!valid_module_name(name)) { // Не разрешает формировать путь из некорректного имени.
        fprintf(stderr, "error: invalid module name\n"); // Явно сообщает причину отказа загрузки.
        return NULL; // Прекращает обработку неправильного имени.
    } // Завершает проверку имени.

    ModuleCacheEntry* cached = find_cached_module(name); // Проверяет, загружался ли этот модуль ранее.
    if (cached) return cached->ast; // Повторно использует AST, не читая и не парся файл снова.

    char* path = module_find(name); // Находит файл по настроенному порядку путей.
    if (!path) { // Обрабатывает отсутствие подходящего файла.
        fprintf(stderr, "error: module '%s' was not found\n", name); // Указывает имя неразрешённого модуля.
        return NULL; // Передаёт компилятору признак ошибки импорта.
    } // Завершает проверку найденного пути.

    char* source = read_module_file(path); // Считывает найденный исходный файл целиком.
    if (!source) { // Не запускает лексер с недоступным или частично прочитанным текстом.
        fprintf(stderr, "error: cannot read module '%s' from '%s'\n", name, path); // Сохраняет имя и путь в диагностике.
        free(path); // Освобождает путь, которым владела текущая функция.
        return NULL; // Возвращает ошибку чтения вызывающему коду.
    } // Завершает проверку прочитанного исходника.

    Lexer* lexer = lexer_create(source); // Создаёт лексер, который хранит собственную копию текста.
    int token_count = 0; // Подготавливает выходной счётчик токенов.
    Token* tokens = lexer_tokenize(lexer, &token_count); // Разбивает исходник модуля на токены.
    Parser* parser = parser_create(tokens, token_count); // Создаёт парсер для токенизированного модуля.
    BlockNode* ast = lexer->had_error ? NULL : parser_parse_module(parser); // Не парсит файл после лексической ошибки и не требует main.
    if (!ast && !lexer->had_error) { // Отличает синтаксическую ошибку от уже выведенной ошибки лексера.
        fprintf(stderr, "error: failed to parse module '%s'\n", name); // Сообщает, что модуль не образовал корректное AST.
    } // Завершает обработку ошибки парсинга.

    parser_destroy(parser); // Освобождает таблицы символов и сигнатур парсера.
    tokens_free(tokens, token_count); // Освобождает строки токенов после построения AST.
    lexer_destroy(lexer); // Освобождает копию исходника, принадлежащую лексеру.
    free(source); // Освобождает текстовый буфер, созданный read_module_file.
    free(path); // Освобождает найденный путь после завершения разбора.

    if (!ast) return NULL; // Не кэширует модуль, который не удалось корректно разобрать.

    ModuleCacheEntry* entry = xmalloc(sizeof(ModuleCacheEntry)); // Создаёт постоянную запись кэша для готового AST.
    entry->name = xstrdup(name); // Копирует имя, чтобы кэш не зависел от токена импорта.
    entry->ast = ast; // Передаёт кэшу владение корневым деревом модуля.
    entry->next = module_cache; // Подвязывает прежний список за новой записью.
    module_cache = entry; // Обновляет начало списка кэшированных модулей.
    return ast; // Возвращает AST; его освобождение выполняет module_clear_cache.
} // Завершает загрузку и кэширование модуля.

void module_clear_cache(void) { // Освобождает кэшированные AST и контекст поиска перед завершением компиляции.
    while (module_cache) { // Удаляет записи до опустошения связанного списка.
        ModuleCacheEntry* entry = module_cache; // Сохраняет текущую запись перед сдвигом начала списка.
        module_cache = entry->next; // Перемещает голову к следующему элементу до освобождения текущего.
        ast_free((ASTNode*)entry->ast); // Рекурсивно освобождает AST, которым владел кэш.
        free(entry->name); // Освобождает скопированное имя модуля.
        free(entry); // Освобождает саму запись кэша.
    } // Завершает освобождение всех загруженных модулей.
    free(source_directory); // Освобождает сохранённый каталог исходного файла.
    source_directory = NULL; // Сбрасывает указатель, чтобы следующий вызов начинал чисто.
    free(executable_directory); // Освобождает сохранённый каталог исполняемого файла.
    executable_directory = NULL; // Сбрасывает контекст bundled stdlib.
} // Завершает полную очистку состояния резолвера.
