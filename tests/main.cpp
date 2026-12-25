#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "crypt.h"

int main(int argc, char** argv) {
    // The real cost of a password would take most of the time of the tests. One test uses it.
    ded::crypt::testing::set_default_work(10);
    return doctest::Context(argc, argv).run();
}
