#include <string>

#include "test_framework.h"
#include "version.h"

TEST(Version, HasName) {
    std::string v = mtcc::versionString();
    EXPECT_TRUE(v.find("mini-tinycc") != std::string::npos);
}
