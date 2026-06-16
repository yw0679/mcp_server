#include <iostream>

int cpp_add(int left, int right) {
    return left + right;
}

double cpp_add(double left, double right) {
    return left + right;
}

namespace demo {

int namespaced_add(int left, int right) {
    return left + right;
}

}

extern "C" int cpp_c_abi_add(int left, int right) {
    return left + right;
}

extern "C" void cpp_c_abi_print_sum(int left, int right) {
    std::cout << "cpp_c_abi_add(" << left << ", " << right << ") = "
              << cpp_c_abi_add(left, right) << '\n';
}
