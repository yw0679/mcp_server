# Name Mangling Demo

这个 demo 用来验证三件事：

1. 普通 C 函数的符号名通常比较直接。
2. 普通 C++ 函数会因为 name mangling 变成编码后的符号名。
3. `extern "C"` 的 C++ 函数会按 C 风格导出，更适合被 `dlsym` 查找。

## 文件说明

- `c_symbol_demo.c`
  - 普通 C 函数：`c_add`、`c_print_sum`
- `cpp_symbol_demo.cpp`
  - 普通 C++ 函数：`cpp_add(int, int)`
  - C++ 重载函数：`cpp_add(double, double)`
  - 命名空间函数：`demo::namespaced_add`
  - `extern "C"` 函数：`cpp_c_abi_add`、`cpp_c_abi_print_sum`

## 编译

```bash
cd /home/celeste/codexProject/MCP/mcp_server/demo/name_mangling_demo
make
```

## 查看符号

### 1. 看 C 目标文件

```bash
nm c_symbol_demo.o
```

关注 `c_add`、`c_print_sum`。

### 2. 看 C++ 目标文件

```bash
nm cpp_symbol_demo.o
```

你会看到 `_Z...` 一类名字。

### 3. 把 C++ 改编名还原

```bash
nm cpp_symbol_demo.o | c++filt
```

重点关注这些符号：

- `cpp_add(int, int)`
- `cpp_add(double, double)`
- `demo::namespaced_add(int, int)`
- `cpp_c_abi_add`

你会发现只有 `extern "C"` 的符号名基本保持原样。

### 4. 看共享库导出符号

```bash
nm -D libcpp_symbol_demo.so | c++filt
nm -D libc_symbol_demo.so
```

### 5. 看更底层的 ELF 符号表

```bash
readelf -Ws libcpp_symbol_demo.so | head -n 50
```

## 面试回答思路

如果面试官问“你怎么知道 C++ 编译后函数名会变”，可以这样说：

1. 我会做一个最小实验，分别写 C 函数、普通 C++ 函数和 `extern "C"` 函数。
2. 把它们编译成 `.o` 或 `.so`。
3. 用 `nm` / `readelf` 看符号表。
4. 再用 `c++filt` 还原 C++ mangled name。
5. 这样我不是背概念，而是从编译产物直接验证。
