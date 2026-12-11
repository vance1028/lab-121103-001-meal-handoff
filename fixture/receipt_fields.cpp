#include <iostream>
#include <string>

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.rfind("receipt group=", 0) == 0 || line.rfind("exit_stock_delta=", 0) == 0) {
            std::cout << line << '\n';
        }
    }
    return std::cin.bad() ? 1 : 0;
}
