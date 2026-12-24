#include "fk_test.h"

#include <cstring>
#include <exception>
#include <iostream>

namespace fktest {
namespace {
int failures = 0;
constexpr int kMaxReportsPerTest = 10;
}

std::vector<TestCase> &registry() {
    static std::vector<TestCase> tests;
    return tests;
}

void reportFailure(const char *file, int line, const std::string &message) {
    if (++failures <= kMaxReportsPerTest) std::cerr << "    " << file << ":" << line << ": " << message << "\n";
    else if (failures == kMaxReportsPerTest + 1) std::cerr << "    (altri fallimenti omessi)\n";
}

}

// Uso: forgekernel_tests [filtro]  (esegue i test il cui nome contiene il filtro)
//      forgekernel_tests --list | --exact nome  (per dividere la suite in processi)
int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--list")) {
        for (const fktest::TestCase &test : fktest::registry()) std::cout << test.name << "\n";
        return 0;
    }
    const bool exact = argc == 3 && !std::strcmp(argv[1], "--exact");
    const char *filter = exact ? argv[2] : argc > 1 ? argv[1] : nullptr;
    int run = 0, failed = 0;
    for (const fktest::TestCase &test : fktest::registry()) {
        if (filter && (exact ? std::strcmp(test.name, filter) != 0 : !std::strstr(test.name, filter))) continue;
        ++run;
        fktest::failures = 0;
        try {
            test.function();
        } catch (const std::exception &error) {
            fktest::reportFailure(__FILE__, __LINE__, std::string("eccezione: ") + error.what());
        } catch (...) {
            fktest::reportFailure(__FILE__, __LINE__, "eccezione sconosciuta");
        }
        const bool ok = fktest::failures == 0;
        if (!ok) ++failed;
        std::cout << (ok ? "[  OK  ] " : "[ FAIL ] ") << test.name;
        if (!ok) std::cout << " (" << fktest::failures << " controlli falliti)";
        std::cout << std::endl;
    }
    if (run == 0) {
        std::cerr << "Nessun test eseguito";
        if (filter) std::cerr << " per il filtro '" << filter << "'";
        std::cerr << std::endl;
        return 1;
    }
    std::cout << run - failed << "/" << run << " test superati" << std::endl;
    return failed == 0 ? 0 : 1;
}
