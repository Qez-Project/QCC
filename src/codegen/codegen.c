/*
 * Copyright (c) 2026 Emir (QeZzhi) - Qez Project
 * File: codegen.c
 * Created: 2026-12-10 11:50
 */

// ============================================================
// codegen.c — генератор байт-кода для QCC
// Превращает AST (дерево разбора) в байт-код для QezVM.
// codegen.c — bytecode generator for QCC
// Converts AST (parse tree) into bytecode for QezVM.
// ============================================================

#include "codegen.h" // Подключение заголовка codegen | Connecting codegen header

#include <stdio.h>  // fprintf, snprintf | fprintf, snprintf
#include <inttypes.h> // PRIu32 для кодирования зарезервированной цели вызова.
#include <string.h> // strcmp | strcmp
#include <stdlib.h> // free | free
#include <stdint.h> // uint32_t для идентификатора нативного вызова.
#include "../common/native_targets.h" // Зарезервированные ID native-вызовов QezVM.
#include "../common/xalloc.h" // xrealloc | xrealloc

static int native_target_for_name(const char* name, uint32_t* target) { // Преобразует имя встроенной функции в зарезервированную цель.
    if (strcmp(name, "__native_print") == 0) { // Находит вывод без перевода строки.
        *target = QEZVM_NATIVE_PRINT_TARGET; // Использует общий с VM идентификатор.
        return 1; // Сообщает, что вызов не требует поиска функции в AST.
    } // Завершает сопоставление print.
    if (strcmp(name, "__native_println") == 0) { // Находит вывод с переводом строки.
        *target = QEZVM_NATIVE_PRINTLN_TARGET; // Использует общий с VM идентификатор.
        return 1; // Сообщает, что вызов не требует поиска функции в AST.
    } // Завершает сопоставление println.
    return 0; // Оставляет обычные Qora-функции без изменений.
} // Завершает сопоставление имени native-функции.

static int is_native_target_argument(const char* argument) { // Отличает уже закодированный native target от индекса функции.
    if (!argument) return 0; // Обычная ошибка отсутствующей цели остаётся сериализатору.
    uint32_t target; // Принимает идентификатор при сопоставлении известного имени.
    char encoded[32]; // Хранит десятичную запись зарезервированной цели.
    if (native_target_for_name("__native_print", &target)) { // Получает общий ID print.
        snprintf(encoded, sizeof(encoded), "%" PRIu32, target); // Формирует формат аргумента Bytecode.
        if (strcmp(argument, encoded) == 0) return 1; // Не запускает AST-поиск для native print.
    } // Завершает проверку print.
    if (native_target_for_name("__native_println", &target)) { // Получает общий ID println.
        snprintf(encoded, sizeof(encoded), "%" PRIu32, target); // Формирует формат аргумента Bytecode.
        if (strcmp(argument, encoded) == 0) return 1; // Не запускает AST-поиск для native println.
    } // Завершает проверку println.
    return 0; // Считает остальные аргументы адресами Qora-функций.
} // Завершает распознавание зарезервированной цели.

typedef struct LoopContext { // Контекст переходов для текущего вложенного цикла.
    int continue_target; // Адрес начала проверки условия для continue.
    int* break_jumps; // Индексы переходов, которые выходят из этого цикла.
    int break_count; // Число отложенных переходов break.
    int break_capacity; // Выделенная ёмкость списка переходов break.
    int* continue_jumps; // Индексы continue, чей адрес шага цикла ещё неизвестен.
    int continue_count; // Число отложенных переходов continue.
    int continue_capacity; // Выделенная ёмкость списка переходов continue.
} LoopContext; // Контекст управления циклом.

static void loop_add_break(LoopContext* loop, int jump_index) { // Сохраняет переход break до определения конца цикла.
    if (loop->break_count >= loop->break_capacity) { // Проверяет, осталось ли место в списке.
        loop->break_capacity = loop->break_capacity ? loop->break_capacity * 2 : 4; // Увеличивает список по мере необходимости.
        loop->break_jumps = xrealloc(loop->break_jumps,
                                     sizeof(int) * (size_t)loop->break_capacity); // Выделяет место для новых переходов.
    } // Завершает проверку ёмкости списка.
    loop->break_jumps[loop->break_count++] = jump_index; // Добавляет индекс перехода к списку.
} // Завершает сохранение перехода break.

static void loop_add_continue(LoopContext* loop, int jump_index) { // Сохраняет continue до определения шага цикла.
    if (loop->continue_count >= loop->continue_capacity) {
        loop->continue_capacity = loop->continue_capacity ? loop->continue_capacity * 2 : 4;
        loop->continue_jumps = xrealloc(loop->continue_jumps,
                                        sizeof(int) * (size_t)loop->continue_capacity);
    }
    loop->continue_jumps[loop->continue_count++] = jump_index;
} // Завершает сохранение перехода continue.

static void emit_conversion(Bytecode* bc, ValueType type) { // Преобразует значение стека к объявленному типу.
    if (type == TYPE_FLOAT) bytecode_add(bc, OP_TO_FLOAT, ""); // Нормализует результат к float.
    else if (type == TYPE_LONG) bytecode_add(bc, OP_TO_LONG, ""); // Нормализует результат к long.
    else if (type == TYPE_BOOL) bytecode_add(bc, OP_TO_BOOL, ""); // Проверяет допустимое логическое значение.
    else if (type == TYPE_DOUBLE) bytecode_add(bc, OP_TO_DOUBLE, ""); // Нормализует результат к double.
} // Завершает генерацию необходимой инструкции конверсии.

// 0 — успех, -1 — ошибка (сообщение уже напечатано)
// 0 — success, -1 — error (message already printed)
// ------------------------------------------------------------
// gen_node — рекурсивно генерирует байт-код для одного узла AST
// ------------------------------------------------------------
static int gen_node(Bytecode* bc, const ASTNode* node, LoopContext* loop) { // Генерация байт-кода с контекстом цикла
    switch (node->type) { // Смотрим тип узла | Check node type
        
        // ----- Узел-число -----
        case NODE_NUMBER: { // Число | Number
            const NumberNode* n = (const NumberNode*)node; // Приводим к NumberNode | Cast to NumberNode
            char buf[32]; // Буфер для числа | Buffer for number
            snprintf(buf, sizeof(buf), "%d", n->value); // Превращаем число в строку | Convert number to string
            bytecode_add(bc, OP_PUSH, buf); // Добавляем инструкцию PUSH | Add PUSH instruction
            return 0; // Успех | Success
        } // Завершаем ветку обработки узла-числа

        case NODE_FLOAT: { // Обрабатываем узел числа с одинарной точностью
            const FloatNode* n = (const FloatNode*)node; // Получаем данные узла FLOAT
            char buf[32]; // Резервируем текстовый буфер для значения
            snprintf(buf, sizeof(buf), "%.17g", (double)n->value); // Форматируем значение float
            bytecode_add(bc, OP_PUSH_FLOAT, buf); // Помещаем float в стек байт-кода
            return 0; // Сообщаем об успешной генерации
        } // Завершаем ветку обработки узла float

        case NODE_DOUBLE: { // Обрабатываем узел числа двойной точности
            const DoubleNode* n = (const DoubleNode*)node; // Получаем данные узла DOUBLE
            char buf[32]; // Резервируем текстовый буфер для значения
            snprintf(buf, sizeof(buf), "%.17g", n->value); // Форматируем значение double
            bytecode_add(bc, OP_PUSH_DOUBLE, buf); // Помещаем double в стек байт-кода
            return 0; // Сообщаем об успешной генерации
        } // Завершаем ветку обработки узла double

        case NODE_LONG: { // Обрабатываем узел 64-битного целого
            const LongNode* n = (const LongNode*)node; // Получаем данные узла LONG
            char buf[32]; // Резервируем текстовый буфер для значения
            snprintf(buf, sizeof(buf), "%lld", (long long)n->value); // Форматируем 64-битное целое
            bytecode_add(bc, OP_PUSH_LONG, buf); // Помещаем long в стек байт-кода
            return 0; // Сообщаем об успешной генерации
        } // Завершаем ветку обработки узла long

        case NODE_BOOL: { // Обрабатываем булев узел
            const BoolNode* n = (const BoolNode*)node; // Получаем данные узла BOOL
            bytecode_add(bc, OP_PUSH_BOOL, n->value ? "1" : "0"); // Кодируем булево значение как 1 или 0
            return 0; // Сообщаем об успешной генерации
        } // Завершаем ветку обработки узла bool

        case NODE_RETURN: { // Обрабатываем узел возврата
            const ReturnNode* n = (const ReturnNode*)node; // Получаем выражение возврата.
            if (n->value) { // Не помещает значение на стек для return; из void-функции.
                if (gen_node(bc, n->value, loop) != 0) return -1; // Сначала вычисляет возвращаемое выражение.
                emit_conversion(bc, n->return_type); // Приводит результат к типу сигнатуры.
            } // Завершает подготовку возвращаемого значения.
            bytecode_add(bc, OP_LEAVE, ""); // Освобождает локальные данные до закрытия кадра.
            bytecode_add(bc, OP_RET, ""); // Завершает выполнение значением с вершины стека.
            return 0; // Сообщаем об успешной генерации
        } // Завершаем ветку обработки узла возврата
        
        case NODE_STRING: { // Обрабатываем узел строкового литерала
            const StringNode* n = (const StringNode*)node; // Получаем данные строкового узла
            bytecode_add(bc, OP_PUSH_STRING, n->value); // Помещает строковое значение на стек
            return 0; // Сообщает об успешной генерации
        } // Завершает ветку обработки строки

        case NODE_CHAR: { // Обрабатывает ASCII-символ
            const CharNode* n = (const CharNode*)node; // Получает данные символьного узла
            char value[4]; // Резервирует буфер для десятичного ASCII-кода
            snprintf(value, sizeof(value), "%u", (unsigned int)n->value); // Преобразует код символа в текст
            bytecode_add(bc, OP_PUSH_CHAR, value); // Помещает символ на стек
            return 0; // Сообщаем об успешной генерации
        } // Завершает ветку обработки символа
        
        // ----- Узел-переменная -----
        case NODE_VAR: { // Переменная | Variable
            const VarNode* n = (const VarNode*)node; // Приводим к VarNode | Cast to VarNode
            bytecode_add(bc, OP_LOAD, n->name); // Добавляем инструкцию LOAD | Add LOAD instruction
            return 0; // Успех | Success
        } // Завершаем ветку обработки вывода строки

        case NODE_ARRAY_DECL: { // Выделяет память для массива и сохраняет его хэндл в переменной.
            const ArrayDeclNode* n = (const ArrayDeclNode*)node; // Получает имя и размер массива.
            char size[32]; // Подготавливает операнд фиксированного размера.
            snprintf(size, sizeof(size), "%d", n->size); // Кодирует размер для нового opcode.
            bytecode_add(bc, OP_NEW_ARRAY, size); // Создаёт массив со значениями int по умолчанию.
            bytecode_add(bc, OP_STORE, n->name); // Сохраняет хэндл массива в таблице переменных VM.
            return 0; // Сообщает об успешной генерации.
        } // Завершает генерацию объявления массива.

        case NODE_ARRAY_INDEX: { // Загружает элемент массива как значение выражения.
            const ArrayIndexNode* n = (const ArrayIndexNode*)node; // Получает имя массива и выражение индекса.
            bytecode_add(bc, OP_LOAD, n->name); // Помещает хэндл массива первым операндом.
            if (gen_node(bc, n->index, loop) != 0) return -1; // Вычисляет индекс вторым операндом.
            bytecode_add(bc, OP_LOAD_INDEX, ""); // Заменяет хэндл и индекс значением элемента.
            return 0; // Сообщает об успешной генерации.
        } // Завершает генерацию чтения массива.

        case NODE_ARRAY_ASSIGN: { // Вычисляет адрес элемента и записываемое значение.
            const ArrayAssignNode* n = (const ArrayAssignNode*)node; // Получает массив, индекс и значение.
            bytecode_add(bc, OP_LOAD, n->name); // Помещает хэндл массива первым.
            if (gen_node(bc, n->index, loop) != 0) return -1; // Вычисляет индекс вторым.
            if (gen_node(bc, n->value, loop) != 0) return -1; // Вычисляет присваиваемое значение последним.
            emit_conversion(bc, n->type); // Приводит значение к типу элемента массива.
            bytecode_add(bc, OP_STORE_INDEX, ""); // Записывает элемент, потребляя три операнда.
            return 0; // Сообщает об успешной генерации.
        } // Завершает генерацию индексного присваивания.
        
        // ----- Узел-объявление переменной (let) -----
        case NODE_LET: { // Let | Let
            const LetNode* n = (const LetNode*)node; // Приводим к LetNode | Cast to LetNode
            if (gen_node(bc, n->value, loop) != 0) return -1; // Сначала генерируем выражение справа | First generate right expression
            emit_conversion(bc, n->type); // Приводит инициализатор к типу объявленной переменной.
            bytecode_add(bc, OP_STORE, n->name); // Потом сохраняем в переменную | Then store to variable
            return 0; // Успех | Success
        } // Завершаем ветку объявления переменной

        case NODE_ASSIGN: { // Обрабатываем узел присваивания
            const AssignNode* n = (const AssignNode*)node; // Получаем данные узла присваивания
            if (gen_node(bc, n->value, loop) != 0) return -1; // Генерируем новое значение или прерываемся при ошибке
            emit_conversion(bc, n->type); // Сохраняет присваиваемое значение с типом целевой переменной.
            bytecode_add(bc, OP_STORE, n->name); // Сохраняем значение в указанную переменную
            return 0; // Сообщаем об успешной генерации
        } // Завершаем ветку присваивания

        case NODE_BLOCK: { // Обрабатываем узел блока операторов
            const BlockNode* n = (const BlockNode*)node; // Получаем данные блока операторов
            for (int i = 0; i < n->count; i++) { // Перебираем все операторы блока
                if (gen_node(bc, n->statements[i], loop) != 0) return -1; // Генерируем оператор или прерываемся при ошибке
            } // Завершаем перебор операторов блока
            return 0; // Сообщаем об успешной генерации блока
        } // Завершаем ветку блока

        case NODE_IF: { // Обрабатываем узел условного оператора
            const IfNode* n = (const IfNode*)node; // Получаем данные условного узла
            if (gen_node(bc, n->condition, loop) != 0) return -1; // Генерируем вычисление условия

            int false_jump = bc->count; // Запоминаем место перехода при ложном условии
            bytecode_add(bc, OP_JUMP_IF_FALSE, "0"); // Добавляем временный условный переход
            if (gen_node(bc, n->then_branch, loop) != 0) return -1; // Генерируем ветку при истинном условии

            if (n->else_branch) { // Есть ветка else
                int end_jump = bc->count; // Запоминаем место перехода после ветки then
                bytecode_add(bc, OP_JUMP, "0"); // Добавляем временный переход к концу if
                if (!bytecode_patch_jump(bc, false_jump, bc->count)) {
                    fprintf(stderr, "error: could not patch if branch\n"); // Сообщаем об ошибке исправления перехода
                    return -1; // Прерываем генерацию
                } // Завершаем проверку исправления перехода ветки if
                if (gen_node(bc, n->else_branch, loop) != 0) return -1; // Генерируем ветку else
                if (!bytecode_patch_jump(bc, end_jump, bc->count)) {
                    fprintf(stderr, "error: could not patch else branch\n"); // Сообщаем об ошибке исправления перехода else
                    return -1; // Прерываем генерацию
                } // Завершаем проверку исправления перехода ветки else
            } else if (!bytecode_patch_jump(bc, false_jump, bc->count)) { // Исправляем переход при отсутствии ветки else
                fprintf(stderr, "error: could not patch if branch\n"); // Сообщаем об ошибке исправления ветки if
                return -1; // Прерываем генерацию
            } // Завершаем ветку исправления перехода без else
            return 0; // Сообщаем об успешной генерации условного узла
        } // Завершаем ветку обработки if

        case NODE_WHILE: { // Генерирует цикл с проверкой условия перед итерацией.
            const WhileNode* n = (const WhileNode*)node; // Получает условие и тело цикла.
            int loop_start = bc->count; // Запоминает адрес повторной проверки условия.
            if (gen_node(bc, n->condition, loop) != 0) return -1; // Вычисляет условие на каждой итерации.

            int false_jump = bc->count; // Запоминает переход для выхода при ложном условии.
            bytecode_add(bc, OP_JUMP_IF_FALSE, "0"); // Временно оставляет адрес выхода незаполненным.

            LoopContext current = {0}; // Создаёт контекст переходов этого цикла.
            current.continue_target = loop_start; // Continue повторно проверяет условие while.
            if (gen_node(bc, n->body, &current) != 0) { // Генерирует тело с контекстом текущего цикла.
                free(current.break_jumps); // Освобождает список переходов при ошибке.
                return -1; // Прерывает генерацию.
            } // Завершает генерацию тела.

            bytecode_add(bc, OP_JUMP, "0"); // Добавляет обратный переход для следующей итерации.
            if (!bytecode_patch_jump(bc, bc->count - 1, loop_start)) { // Устанавливает адрес проверки условия.
                fprintf(stderr, "error: could not patch while loop\n"); // Сообщает об ошибке адреса цикла.
                free(current.break_jumps); // Освобождает список переходов.
                return -1; // Прерывает генерацию.
            } // Завершает исправление обратного перехода.

            int loop_end = bc->count; // Запоминает первую инструкцию после цикла.
            if (!bytecode_patch_jump(bc, false_jump, loop_end)) { // Направляет ложное условие за цикл.
                fprintf(stderr, "error: could not patch while condition\n"); // Сообщает об ошибке условия цикла.
                free(current.break_jumps); // Освобождает список переходов.
                return -1; // Прерывает генерацию.
            } // Завершает исправление условного перехода.
            for (int i = 0; i < current.break_count; i++) { // Исправляет все break текущего цикла.
                if (!bytecode_patch_jump(bc, current.break_jumps[i], loop_end)) { // Направляет break за цикл.
                    fprintf(stderr, "error: could not patch break\n"); // Сообщает об ошибке адреса break.
                    free(current.break_jumps); // Освобождает список переходов.
                    return -1; // Прерывает генерацию.
                } // Завершает исправление одного break.
            } // Завершает исправление всех переходов break.
            free(current.break_jumps); // Освобождает список после исправления адресов.
            free(current.continue_jumps); // Освобождает пустой список continue.
            return 0; // Сообщает об успешной генерации цикла.
        } // Завершает обработку while.

        case NODE_FOR: { // Генерирует цикл с инициализатором, условием и шагом.
            const ForNode* n = (const ForNode*)node;
            if (n->initializer && gen_node(bc, n->initializer, loop) != 0) return -1;

            int loop_start = bc->count;
            if (n->condition) {
                if (gen_node(bc, n->condition, loop) != 0) return -1;
            } else {
                bytecode_add(bc, OP_PUSH_BOOL, "1");
            }
            int false_jump = bc->count;
            bytecode_add(bc, OP_JUMP_IF_FALSE, "0");

            LoopContext current = {0};
            current.continue_target = -1;
            if (gen_node(bc, n->body, &current) != 0) {
                free(current.break_jumps);
                free(current.continue_jumps);
                return -1;
            }

            int increment_target = bc->count;
            for (int i = 0; i < current.continue_count; i++) {
                if (!bytecode_patch_jump(bc, current.continue_jumps[i], increment_target)) {
                    fprintf(stderr, "error: could not patch for continue\n");
                    free(current.break_jumps);
                    free(current.continue_jumps);
                    return -1;
                }
            }
            if (n->increment && gen_node(bc, n->increment, &current) != 0) {
                free(current.break_jumps);
                free(current.continue_jumps);
                return -1;
            }
            bytecode_add(bc, OP_JUMP, "0");
            if (!bytecode_patch_jump(bc, bc->count - 1, loop_start)) {
                fprintf(stderr, "error: could not patch for loop\n");
                free(current.break_jumps);
                free(current.continue_jumps);
                return -1;
            }

            int loop_end = bc->count;
            if (!bytecode_patch_jump(bc, false_jump, loop_end)) {
                fprintf(stderr, "error: could not patch for condition\n");
                free(current.break_jumps);
                free(current.continue_jumps);
                return -1;
            }
            for (int i = 0; i < current.break_count; i++) {
                if (!bytecode_patch_jump(bc, current.break_jumps[i], loop_end)) {
                    fprintf(stderr, "error: could not patch break\n");
                    free(current.break_jumps);
                    free(current.continue_jumps);
                    return -1;
                }
            }
            free(current.break_jumps);
            free(current.continue_jumps);
            return 0;
        } // Завершает обработку for.

        case NODE_BREAK: { // Генерирует выход из ближайшего цикла.
            if (!loop) { // Защищает генератор от некорректного AST.
                fprintf(stderr, "error: break outside loop\n"); // Сообщает об отсутствии цикла.
                return -1; // Прерывает генерацию.
            } // Завершает проверку контекста цикла.
            int jump = bc->count; // Запоминает индекс будущего перехода.
            bytecode_add(bc, OP_JUMP, "0"); // Создаёт переход, адрес которого задаст конец цикла.
            loop_add_break(loop, jump); // Сохраняет переход в ближайшем цикле.
            return 0; // Сообщает об успешной генерации.
        } // Завершает обработку break.

        case NODE_CONTINUE: { // Генерирует переход к проверке условия ближайшего цикла.
            if (!loop) { // Защищает генератор от некорректного AST.
                fprintf(stderr, "error: continue outside loop\n"); // Сообщает об отсутствии цикла.
                return -1; // Прерывает генерацию.
            } // Завершает проверку контекста цикла.
            if (loop->continue_target >= 0) {
                char target[32]; // Резервирует текстовый буфер адреса перехода.
                snprintf(target, sizeof(target), "%d", loop->continue_target);
                bytecode_add(bc, OP_JUMP, target);
            } else {
                int jump = bc->count;
                bytecode_add(bc, OP_JUMP, "0");
                loop_add_continue(loop, jump);
            }
            return 0; // Сообщает об успешной генерации.
        } // Завершает обработку continue.

        case NODE_EXPR_STMT: { // Генерирует выражение-оператор с удалением его результата со стека.
            const ExprStmtNode* n = (const ExprStmtNode*)node; // Получает выражение из узла оператора.
            if (gen_node(bc, n->expression, loop) != 0) return -1; // Генерирует выражение.
            if (n->expression->type != NODE_CALL || // Значимые выражения оставляют результат на стеке.
                ((const CallNode*)n->expression)->return_type != TYPE_VOID) { // Исключает POP после вызова void.
                bytecode_add(bc, OP_POP, ""); // Удаляет результат выражения; void-вызов его не создаёт.
            } // Завершает удаление временного результата.
            return 0; // Сообщает об успешной генерации оператора.
        } // Завершает обработку expression statement.

        case NODE_CALL: { // Генерирует вычисление аргументов и переход к функции.
            const CallNode* n = (const CallNode*)node; // Получает сигнатуру и аргументы AST-вызова.
            for (int i = 0; i < n->argument_count; i++) { // Сохраняет порядок вычисления аргументов слева направо.
                if (gen_node(bc, n->arguments[i], loop) != 0) return -1; // Вычисляет очередной аргумент.
                emit_conversion(bc, n->parameter_types[i]); // Подготавливает тип аргумента, ожидаемый параметром.
            } // Завершает помещение аргументов на стек.
            uint32_t native_target; // Проверяет, является ли вызов встроенной функцией.
            if (native_target_for_name(n->name, &native_target)) { // Отделяет native от разрешаемых по AST вызовов.
                char target[32]; // Готовит текстовое представление поля адреса.
                snprintf(target, sizeof(target), "%" PRIu32, native_target); // Записывает согласованный native ID.
                bytecode_add_call(bc, target, n->argument_count); // Кодирует OP_CALL без поиска определения в AST.
            } else { // Оставляет вызовы функций Qora по имени до общего patch-прохода.
                bytecode_add_call(bc, n->name, n->argument_count); // Записывает обычный вызов для разрешения по AST.
            } // Завершает выбор native или обычного вызова.
            return 0; // Сообщает об успешной генерации вызова.
        } // Завершает генерацию узла вызова.
        
        // ----- Узел-вывод (print) -----
        case NODE_PRINT: { // Print | Print
            const PrintNode* n = (const PrintNode*)node; // Приводим к PrintNode | Cast to PrintNode
            if (gen_node(bc, n->value, loop) != 0) return -1; // Генерируем выражение | Generate expression
            
            bytecode_add(bc, OP_PRINT, ""); // Выводит верхнее значение стека любого поддерживаемого типа
            if (n->newline) {
                bytecode_add(bc, OP_NEWLINE, ""); // Добавляем инструкцию перевода строки
            } // Завершаем условие перевода строки
            return 0; // Успех | Success
        } // Завершаем ветку обработки вывода
        
        // ----- Узел-бинарная операция -----
        case NODE_BINARY_OP: { // Операция | Operation
            const BinaryOpNode* n = (const BinaryOpNode*)node; // Приводим к BinaryOpNode | Cast to BinaryOpNode
            if (strcmp(n->op, "&&") == 0 || strcmp(n->op, "||") == 0) { // Логические операторы вычисляют правую часть по необходимости.
                if (gen_node(bc, n->left, loop) != 0) return -1; // Сначала проверяет левый операнд.
                int branch = bc->count; // Запоминает переход по значению левого операнда.
                bytecode_add(bc, OP_JUMP_IF_FALSE, "0"); // Условный переход потребляет значение условия.

                if (strcmp(n->op, "&&") == 0) { // При false для И результат уже известен.
                    if (gen_node(bc, n->right, loop) != 0) return -1; // Вычисляет правый операнд только при true.
                    bytecode_add(bc, OP_NOT, ""); // Нормализует правую часть к bool через инверсию.
                    bytecode_add(bc, OP_NOT, ""); // Восстанавливает truthiness как bool.
                    int end_jump = bc->count; // Запоминает переход мимо false-ветки.
                    bytecode_add(bc, OP_JUMP, "0"); // Перепрыгивает через результат false.
                    int false_label = bc->count; // Адрес результата short-circuit false.
                    bytecode_add(bc, OP_PUSH_BOOL, "0"); // Возвращает каноническое false.
                    if (!bytecode_patch_jump(bc, branch, false_label) ||
                        !bytecode_patch_jump(bc, end_jump, bc->count)) {
                        fprintf(stderr, "error: could not patch logical AND\n"); // Сообщает о неверном переходе.
                        return -1; // Прерывает генерацию.
                    }
                } else { // При true для ИЛИ вычисление завершается без правого операнда.
                    bytecode_add(bc, OP_PUSH_BOOL, "1"); // Возвращает каноническое true.
                    int end_jump = bc->count; // Запоминает переход мимо правой ветки.
                    bytecode_add(bc, OP_JUMP, "0"); // Пропускает правый операнд.
                    int right_label = bc->count; // Адрес вычисления правой части при false слева.
                    if (!bytecode_patch_jump(bc, branch, right_label)) {
                        fprintf(stderr, "error: could not patch logical OR\n"); // Сообщает о неверном условном переходе.
                        return -1; // Прерывает генерацию.
                    }
                    if (gen_node(bc, n->right, loop) != 0) return -1; // Вычисляет правую часть только при false.
                    bytecode_add(bc, OP_NOT, ""); // Нормализует правую часть к bool через инверсию.
                    bytecode_add(bc, OP_NOT, ""); // Восстанавливает truthiness как bool.
                    if (!bytecode_patch_jump(bc, end_jump, bc->count)) {
                        fprintf(stderr, "error: could not patch logical OR end\n"); // Сообщает о неверном переходе в конец.
                        return -1; // Прерывает генерацию.
                    }
                }
                return 0; // Возвращает результат короткого вычисления.
            }
            if (gen_node(bc, n->left, loop) != 0) return -1; // Генерируем левый операнд | Generate left operand
            if (gen_node(bc, n->right, loop) != 0) return -1; // Генерируем правый операнд | Generate right operand
            
            OpCode op; // Код операции | Operation code
            if (strcmp(n->op, "+") == 0)       op = OP_ADD; // Сложение | Addition
            else if (strcmp(n->op, "-") == 0)  op = OP_SUB; // Вычитание | Subtraction
            else if (strcmp(n->op, "*") == 0)  op = OP_MUL; // Умножение | Multiplication
            else if (strcmp(n->op, "/") == 0)  op = OP_DIV; // Деление | Division
            else if (strcmp(n->op, "==") == 0) op = OP_EQ; // Сопоставляем оператор равенства
            else if (strcmp(n->op, "!=") == 0) op = OP_NE; // Сопоставляем оператор неравенства
            else if (strcmp(n->op, ">") == 0)  op = OP_GT; // Сопоставляем оператор больше
            else if (strcmp(n->op, ">=") == 0) op = OP_GE; // Сопоставляем оператор больше или равно
            else if (strcmp(n->op, "<") == 0)  op = OP_LT; // Сопоставляем оператор меньше
            else if (strcmp(n->op, "<=") == 0) op = OP_LE; // Сопоставляем оператор меньше или равно
            else if (strcmp(n->op, "&&") == 0) op = OP_AND; // Сопоставляем логическое И
            else if (strcmp(n->op, "||") == 0) op = OP_OR; // Сопоставляем логическое ИЛИ
            else { // Неизвестный оператор | Unknown operator
                fprintf(stderr, "error: unknown binary operator '%s'\n", n->op); // Вывод ошибки | Print error
                return -1; // Ошибка | Error
            } // Завершаем проверку известных операторов
            bytecode_add(bc, op, ""); // Добавляем инструкцию операции | Add operation instruction
            return 0; // Успех | Success
        } // Завершаем ветку бинарной операции

        case NODE_UNARY_OP: { // Генерирует логическое НЕ или унарный минус.
            const UnaryOpNode* n = (const UnaryOpNode*)node; // Получает оператор и операнд.
            if (gen_node(bc, n->operand, loop) != 0) return -1; // Сначала вычисляет операнд.
            if (strcmp(n->op, "!") == 0) bytecode_add(bc, OP_NOT, ""); // Инвертирует truthiness операнда.
            else if (strcmp(n->op, "u-") == 0) bytecode_add(bc, OP_NEG, ""); // Меняет знак числового операнда.
            else {
                fprintf(stderr, "error: unknown unary operator '%s'\n", n->op); // Сообщает о неизвестном операторе.
                return -1; // Прерывает генерацию.
            }
            return 0; // Сообщает об успешной генерации унарного выражения.
        } // Завершает обработку унарной операции.
        
        // ----- Неизвестный узел -----
        default: // По умолчанию | Default
            fprintf(stderr, "error: codegen cannot handle node type %d\n", (int)node->type); // Вывод ошибки | Print error
            return -1; // Ошибка | Error
    } // Завершаем выбор типа AST-узла
} // Завершаем рекурсивную генерацию узла

// ------------------------------------------------------------
// codegen_generate — генерирует байт-код для всего блока
// ------------------------------------------------------------
static int generate_function(Bytecode* bc, const FunctionNode* function) { // Генерирует пролог, тело и выход одной функции.
    int is_main = strcmp(function->name, "main") == 0; // Отделяет точку входа от вызываемых функций.
    if (!is_main) bytecode_add(bc, OP_ENTER, ""); // Создаёт кадр перед сохранением параметров и локальных значений.
    for (int i = function->parameter_count - 1; i >= 0; i--) { // Снимает аргументы в обратном порядке со стека.
        const ParamNode* parameter = (const ParamNode*)function->parameters[i]; // Получает описание текущего параметра.
        bytecode_add(bc, OP_STORE, parameter->name); // Связывает аргумент с именем параметра в VM.
    } // Завершает сохранение параметров.
    if (gen_node(bc, function->body, NULL) != 0) return -1; // Генерирует все операторы функции.

    const BlockNode* body = (const BlockNode*)function->body; // Получает список операторов для проверки выхода.
    int ends_with_return = body->count > 0 && // Проверяет, заканчивается ли тело явным возвратом.
        body->statements[body->count - 1]->type == NODE_RETURN; // Избегает добавления второго выхода после последнего return.
    if (function->return_type == TYPE_VOID) { // Автоматически закрывает функции без результата.
        if (!ends_with_return) { // Добавляет неявный возврат, если его нет в конце тела.
            bytecode_add(bc, OP_LEAVE, ""); // Освобождает кадр void-функции.
            bytecode_add(bc, OP_RET, ""); // Возвращает управление вызывающему коду без значения.
        } // Завершает проверку неявного возврата.
    } else if (is_main && !ends_with_return) { // Сохраняет прежний код выхода при отсутствии return в main.
        bytecode_add(bc, OP_EXIT, "0"); // Завершает программу с кодом по умолчанию.
    } // Завершает генерацию выхода функции.
    return 0; // Подтверждает успешную генерацию.
} // Завершает генерацию одной функции.

Bytecode* codegen_generate(BlockNode* block) { // Генерация байт-кода для блока | Generate bytecode for block
    Bytecode* bc = bytecode_create(); // Создаём пустой байт-код | Create empty bytecode
    int main_index = -1; // Сохраняет позицию точки входа для генерации первой.
    for (int i = 0; i < block->count; i++) { // Проверяет все корневые AST-узлы программы.
        if (block->statements[i]->type != NODE_FUNC_DECL) { // Требует, чтобы корень содержал только функции.
            fprintf(stderr, "error: expected function declaration in program AST\n"); // Сообщает о неверном AST.
            bytecode_free(bc); // Освобождает частичный байткод.
            return NULL; // Прерывает codegen для некорректного дерева.
        } // Завершает проверку типа узла.
        const FunctionNode* function = (const FunctionNode*)block->statements[i]; // Получает данные определения.
        if (strcmp(function->name, "main") == 0) main_index = i; // Запоминает функцию-точку входа.
    } // Завершает проверку корневых определений.
    if (main_index < 0) { // Защищает codegen от AST без точки входа.
        fprintf(stderr, "error: missing main function\n"); // Объясняет отсутствие main.
        bytecode_free(bc); // Освобождает байткод, которому нечего запускать.
        return NULL; // Прерывает генерацию.
    } // Завершает проверку точки входа.

    int* targets = xmalloc(sizeof(int) * (size_t)block->count); // Сохраняет адрес каждой функции для патчинга CALL.
    for (int pass = -1; pass < block->count; pass++) { // Делает отдельный первый проход для генерации main.
        int index = pass < 0 ? main_index : pass; // Выбирает main для первого прохода, затем остальные определения.
        if (index == main_index && pass >= 0) continue; // Не генерирует main повторно во втором проходе.
        const FunctionNode* function = (const FunctionNode*)block->statements[index]; // Получает текущую функцию.
        targets[index] = bc->count; // Запоминает её адрес в инструкциях до генерации тела.
        if (generate_function(bc, function) != 0) { // Передаёт генерацию функции общей процедуре.
            free(targets); // Освобождает массив адресов при ошибке.
            bytecode_free(bc); // Освобождает уже сгенерированный байткод.
            return NULL; // Передаёт ошибку генерации вызывающему коду.
        } // Завершает обработку ошибки функции.
    } // Завершает генерацию всех тел.

    for (int i = 0; i < bc->count; i++) { // Проходит по инструкциям для разрешения отложенных вызовов.
        Instruction* instruction = &bc->instructions[i]; // Получает очередную инструкцию байткода.
        if (instruction->op != OP_CALL) continue; // Пропускает опкоды, не являющиеся вызовами.
        if (is_native_target_argument(instruction->arg)) continue; // Сохраняет reserved ID вместо поиска его как функции AST.
        int target_index = -1; // Отмечает отсутствие найденной целевой функции.
        for (int j = 0; j < block->count; j++) { // Ищет определение с именем, сохранённым в CALL.
            const FunctionNode* function = (const FunctionNode*)block->statements[j]; // Получает очередную сигнатуру AST.
            if (strcmp(instruction->arg, function->name) == 0) { // Сравнивает имя вызова и определения.
                target_index = targets[j]; // Берёт ранее сохранённый адрес функции.
                break; // Завершает поиск после совпадения.
            } // Завершает сравнение текущего определения.
        } // Завершает поиск функции.
        if (target_index < 0 || !bytecode_patch_call(bc, i, target_index)) { // Патчит только найденную цель вызова.
            fprintf(stderr, "error: could not resolve function call '%s'\n", // Сообщает о неразрешимом имени.
                    instruction->arg ? instruction->arg : ""); // Защищает сообщение от отсутствующей строки.
            free(targets); // Освобождает массив адресов функций.
            bytecode_free(bc); // Удаляет байткод, содержащий неразрешённый CALL.
            return NULL; // Прерывает генерацию вместо выдачи некорректного файла.
        } // Завершает обработку неразрешённого вызова.
    } // Завершает патчинг вызовов.
    free(targets); // Освобождает таблицу адресов после разрешения CALL.
    return bc; // Возвращаем готовый байт-код | Return ready bytecode
} // Завершаем генерацию байт-кода всего блока