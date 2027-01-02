# QCC (Qora Compiler Collection) 🛠️

**Compiler for the Qora programming language, written in C.**

> ⚠️ **Warning:** The project is under active development. Code may be unstable, and some features may be missing. Stay tuned for updates!

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)
[![Language: C](https://img.shields.io/badge/Language-C-lightgrey.svg)](https://en.wikipedia.org/wiki/C_(programming_language))
[![Build: Make](https://img.shields.io/badge/Build-Makefile-blue.svg)]()
[![Platform: macOS / Linux](https://img.shields.io/badge/Platform-macOS%20%2F%20Linux-blue.svg)]()

---

## 📖 About the Project

**QCC** is the compiler for my own programming language, **Qora**.

**Main goal:** Build a lightweight and understandable compiler that translates Qora code into bytecode for the **[QezVM](https://github.com/Qez-Project/QezVM)** virtual machine.

The project is written from scratch in C (C11 standard) to keep full control over every compilation stage — from reading characters to generating bytecode.

## 🏗 Compiler Architecture

The project is split into logical modules (a classic compiler pipeline):
- 📂 `src/lexer` — Lexical analyzer (tokenization, strings and numbers).
- 📂 `src/parser` — Syntax analyzer (AST construction).
- 📂 `src/ast` — Abstract Syntax Tree (AST).
- 📂 `src/codegen` — Code generator (turns AST into instructions).
- 📂 `src/bytecode` — Bytecode handling and writing `.qc` files for QezVM.
- 📂 `src/common` — Shared structures and utilities (safe memory allocation).

To save bytecode to a file, specify a name after `-o`. QCC automatically adds the `.qc` extension if it is missing:

```sh
./build/qcc examples/hello.q -o test
# Creates test.qc
```

`make test` runs compiler tests and integration scenarios: QCC saves `.qc`, QezVM executes it, and the tests compare stdout and the exit code. It covers `while`/`for` loops, `break`/`continue`, computed `return`, `add` functions, `void` calls, recursion, and preservation of the caller's variables.

Functions are defined by return type, name, and typed parameters, e.g. `int add(int a, int b)`. Signatures are collected for the whole source file, so a function can be defined after its call site. `import module;` is supported for library modules. The bundled standard library in `stdlib/` provides `qio`, imported as `import qio;`, with `print(string)` and `println(string)`. User modules can also be imported, but function prototypes are not supported yet. The entry point is `int main()` with no parameters; its `return` sets the process exit code. By default QezVM is expected in the neighboring `../QezVM` directory; for a different path, set `QEZVM_DIR`.

## 📝 Qora Code Example

`print(...)` outputs a value without a trailing newline; `println(...)` adds a newline after the output.
A variable can be changed by assignment, e.g. `x = 20;`.
Supported features include fixed-size `int` arrays (`int values[10];`) with indexed reads and writes (`values[i] = 5;`); runtime access checks array bounds. Also supported are `if`/`else if`/`else` conditions, `while` and `for` loops, comparisons `==`, `!=`, `<`, `<=`, `>`, `>=`, and logical `&&`, `||`, `!`. The `for` header accepts an optional declaration or expression initializer, optional condition, and optional assignment/expression step, e.g. `for (int i = 0; i < 10; i += 1)`. Logical `&&` and `||` use short-circuit evaluation; unary minus produces negative numbers. Inside loops, `break;` and `continue;` are available. Compound assignments `+=`, `-=`, `*=`, `/=` are also supported.
Standalone expressions such as `42;` are allowed as statements; their result is discarded.
Single-line comments start with `//` and run to the end of the line.

```qora
int main() {
let x = 10;
let y = x * 2 + 3;
bool enabled = true;
bool finished = 0;
print(y);
println(enabled);
println("Say Hello Qora!");
}
```


# QCC (Qora Compiler Collection) 🛠️

**Компилятор для языка программирования Qora, написанный на C.**

> ⚠️ **Внимание:** Проект находится в активной стадии разработки. Код может быть нестабильным, а функции — отсутствовать. Следите за обновлениями!

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)
[![Language: C](https://img.shields.io/badge/Language-C-lightgrey.svg)](https://en.wikipedia.org/wiki/C_(programming_language))
[![Build: Make](https://img.shields.io/badge/Build-Makefile-blue.svg)]()
[![Platform: macOS / Linux](https://img.shields.io/badge/Platform-macOS%20%2F%20Linux-blue.svg)]()

---

## 📖 О проекте

**QCC** — это компилятор для моего собственного языка программирования **Qora**. 

**Главная цель:** Создать легковесный и понятный компилятор, который транслирует код на Qora в байт-код для виртуальной машины **[QezVM](https://github.com/QeZzhi/QezVM)**. 

Проект пишется с нуля на C (стандарт C11), чтобы полностью контролировать каждый этап компиляции — от чтения символов до генерации байт-кода.

## 🏗 Архитектура компилятора

Проект разбит на логические модули (классическая схема компилятора):
- 📂 `src/lexer` — Лексический анализатор (токенизация, поддержка строк и чисел).
- 📂 `src/parser` — Синтаксический анализатор (построение AST).
- 📂 `src/ast` — Абстрактное синтаксическое дерево (AST).
- 📂 `src/codegen` — Генератор кода (превращает AST в инструкции).
- 📂 `src/bytecode` — Работа с байт-кодом и запись файлов `.qc` для QezVM.
- 📂 `src/common` — Общие структуры и утилиты (безопасное выделение памяти).

Чтобы сохранить байт-код в файл, укажи имя после `-o`. QCC автоматически добавит расширение `.qc`, если его ещё нет:

```sh
./build/qcc examples/hello.q -o test
# Создаст test.qc
```

`make test` запускает тесты компилятора и интеграционные сценарии: QCC сохраняет `.qc`, QezVM исполняет его, а тесты сравнивают stdout и код завершения. Проверяются циклы, `break`/`continue`, вычисляемый `return`, функции `add`, `void`-вызовы, рекурсия и сохранность переменных вызывающей функции.

Функции задаются типом результата, именем и типизированными параметрами, например `int add(int a, int b)`. Сигнатуры собираются для всего исходного файла, поэтому функцию можно определить после места вызова. Поддерживается `import module;`. В стандартной библиотеке `stdlib/` есть модуль `qio`, который подключается как `import qio;` и предоставляет `print(string)` и `println(string)`. Также можно подключать пользовательские модули; прототипы функций пока не поддерживаются. Точка входа — `int main()` без параметров; её `return` задаёт код завершения процесса. По умолчанию QezVM ожидается в соседнем каталоге `../QezVM`; для другого пути укажи `QEZVM_DIR`.

## 📝 Пример кода на Qora

`print(...)` выводит значение без переноса строки; `println(...)` переносит строку после вывода.
Переменную можно изменить присваиванием, например `x = 20;`.
Поддерживаются массивы фиксированного размера типа `int` (`int values[10];`) с чтением и записью по индексу (`values[i] = 5;`); выход за границы проверяется во время выполнения. Также поддерживаются условия `if`/`else if`/`else`, циклы `while` и `for`, сравнения `==`, `!=`, `<`, `<=`, `>` и `>=`, а также логические `&&`, `||` и `!`. В заголовке `for` можно указать необязательные инициализатор (объявление или выражение), условие и шаг (присваивание или выражение), например `for (int i = 0; i < 10; i += 1)`. Логические `&&` и `||` вычисляются с коротким замыканием; унарный минус задаёт отрицательные числа. Внутри цикла доступны `break;` и `continue;`. Также поддерживаются составные присваивания `+=`, `-=`, `*=` и `/=`.
Самостоятельные выражения, например `42;`, допустимы как операторы; их результат отбрасывается.
Однострочные комментарии начинаются с `//` и продолжаются до конца строки.

```qora
int main() {
let x = 10;
let y = x * 2 + 3;
bool enabled = true;
bool finished = 0;
print(y);
println(enabled);
println("Say Hello Qora!");
}
