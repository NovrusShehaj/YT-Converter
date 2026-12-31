#include "process_runner.h"
#include "test_helpers.h"

#include <gtest/gtest.h>

#include <string>

#ifndef YTCONV_CLI_PATH
#define YTCONV_CLI_PATH "yt2mp3-cli"
#endif

TEST(Cli, RejectsInvalidQualityBeforeCheckingTools) {
    for (const char* value : {"0", "143", "4321", "1080x", ""}) {
        yt::process::RunOptions options;
        options.timeout_ms = 5000;
        const auto result = yt::process::run({YTCONV_CLI_PATH, "--quality", value,
                                              "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "mp3"},
                                             options);
        EXPECT_EQ(result.exit_code, 2) << value;
        EXPECT_NE(result.stderr_text.find("quality"), std::string::npos) << value;
    }
}

TEST(Cli, RejectsInvalidMp3Bitrate) {
    yt::process::resetShutdownForTests();
    yt::process::RunOptions options;
    options.timeout_ms = 5000;
    const auto result = yt::process::run({YTCONV_CLI_PATH, "--mp3-bitrate", "999k",
                                          "https://www.youtube.com/watch?v=dQw4w9WgXcQ", "mp3"},
                                         options);
    EXPECT_EQ(result.exit_code, 2);
    EXPECT_NE(result.stderr_text.find("YTCONV_MP3_BITRATE"), std::string::npos);
}
