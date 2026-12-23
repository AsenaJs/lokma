#include <cstdlib>
#include <exception>
#include <unistd.h>

namespace __gnu_cxx {

/// What `std::terminate` runs, in the place of the handler of libstdc++, which brings the demangler of C++ names into the
/// executable.
void __verbose_terminate_handler()
{
    static const char message[] = "lokma: std::terminate was called, the program ends\n";
    (void)!write(STDERR_FILENO, message, sizeof(message) - 1);
    abort();
}

}
