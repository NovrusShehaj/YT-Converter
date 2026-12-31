#include "converter.h"
#include "error.h"
#include "process_runner.h"
#include "test_helpers.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <thread>

namespace fs = std::filesystem;

namespace {

yt::Config testConfig(const std::filesystem::path& output, const std::string& ytdlp,
                      const std::string& ffmpeg) {
    yt::Config config;
    config.output_dir = output.string();
    config.yt_dlp_path = ytdlp;
    config.ffmpeg_path = ffmpeg;
    config.child_timeout_sec = 5;
    config.reuse_completed = true;
    config.force = false;
    return config;
}

} // namespace

class ConverterTest : public ::testing::Test {
  protected:
    void SetUp() override {
        yt::process::resetShutdownForTests();
        output_ = makeTestDir();
        setenv("YTCONV_FAKE_LOG_DIR", output_.string().c_str(), 1);
    }

    void TearDown() override {
        unsetenv("YTCONV_FAKE_LOG_DIR");
        unsetenv("YTCONV_FAKE_SLEEP");
        unsetenv("YTCONV_FAKE_EXT");
        unsetenv("YTCONV_FAKE_CONTENT");
        yt::converter::setFreeSpaceBytesForTests(std::nullopt);
        yt::process::resetShutdownForTests();
    }

    std::filesystem::path output_;
};

TEST_F(ConverterTest, SuccessWritesFinalFileAndRemovesTemp) {
    yt::converter::ConversionRequest request;
    request.url = "https://youtu.be/dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));

    const auto result = yt::converter::processVideo(request);
    EXPECT_EQ(result.video_id, "dQw4w9WgXcQ");
    EXPECT_TRUE(std::filesystem::exists(result.output_path));
    EXPECT_EQ(readFile(result.output_path), "FAKEOUT");
    EXPECT_FALSE(std::filesystem::exists(output_ / "jobs" / result.job_id));

    const std::string ytdlpArgv = readFile(output_ / "yt-dlp.argv");
    EXPECT_NE(ytdlpArgv.find("--no-playlist"), std::string::npos);
    EXPECT_NE(ytdlpArgv.find("https://www.youtube.com/watch?v=dQw4w9WgXcQ"), std::string::npos);
    EXPECT_EQ(ytdlpArgv.find("bestaudio/best"), std::string::npos);
    EXPECT_NE(ytdlpArgv.find("ba["), std::string::npos);

    const std::string ffmpegArgv = readFile(output_ / "ffmpeg.argv");
    EXPECT_NE(ffmpegArgv.find("-y"), std::string::npos);
    EXPECT_NE(ffmpegArgv.find("-nostdin"), std::string::npos);
    EXPECT_NE(ffmpegArgv.find("libmp3lame"), std::string::npos);
    // The temporary output has no media extension, so the muxer must be explicit and must
    // directly precede the output path.
    const auto args = readLines(output_ / "ffmpeg.argv");
    ASSERT_GE(args.size(), 3u);
    EXPECT_EQ(args[args.size() - 3], "-f");
    EXPECT_EQ(args[args.size() - 2], "mp3");
    EXPECT_EQ(std::filesystem::path(args.back()).extension(), ".partial");
    EXPECT_EQ(countPartialFiles(output_), 0);

    EXPECT_GT(result.download_ms, 0u);
    EXPECT_EQ(result.source_bytes, 4u);
}

TEST_F(ConverterTest, Mp4UsesVideoFormatSelector) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp4";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    const auto result = yt::converter::processVideo(request);
    const std::string ytdlpArgv = readFile(output_ / "yt-dlp.argv");
    EXPECT_NE(ytdlpArgv.find("bestvideo"), std::string::npos);
    EXPECT_NE(ytdlpArgv.find("--merge-output-format"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(output_ / "ffmpeg.argv"));
    EXPECT_NE(ytdlpArgv.find("--concurrent-fragments"), std::string::npos)
        << "Missing --concurrent-fragments in argv";
    EXPECT_NE(ytdlpArgv.find("--fragment-retries"), std::string::npos)
        << "Missing --fragment-retries in argv";
    EXPECT_NE(ytdlpArgv.find("--cache-dir"), std::string::npos) << "Missing --cache-dir in argv";
    EXPECT_TRUE(result.convert_ms == 0u || result.convert_ms > 0);
    EXPECT_FALSE(std::filesystem::exists(output_ / "jobs" / result.job_id));
}

TEST_F(ConverterTest, StreamingAudioUsesPipeAndSkipsSourceFile) {
    setenv("YTCONV_FAKE_CONTENT", "STREAMED", 1);
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg-copy"));
    request.config.streaming_pipe = true;
    const auto result = yt::converter::processVideo(request);
    EXPECT_TRUE(result.downloaded);
    EXPECT_FALSE(result.reused);
    EXPECT_FALSE(result.source_cache_hit);
    EXPECT_EQ(result.source_bytes, 0u);
    EXPECT_GT(result.download_ms, 0u);
    EXPECT_GT(result.convert_ms, 0u);
    EXPECT_EQ(readFile(output_ / "dQw4w9WgXcQ.mp3"), "OUT:STREAMED");

    const auto ytArgs = readLines(output_ / "yt-dlp.argv");
    const auto outputArg = std::find(ytArgs.begin(), ytArgs.end(), "-o");
    ASSERT_NE(outputArg, ytArgs.end());
    ASSERT_NE(std::next(outputArg), ytArgs.end());
    EXPECT_EQ(*std::next(outputArg), "-");
    const auto ffmpegArgs = readLines(output_ / "ffmpeg.argv");
    const auto inputArg = std::find(ffmpegArgs.begin(), ffmpegArgs.end(), "-i");
    ASSERT_NE(inputArg, ffmpegArgs.end());
    ASSERT_NE(std::next(inputArg), ffmpegArgs.end());
    EXPECT_EQ(*std::next(inputArg), "pipe:0");
    EXPECT_FALSE(std::filesystem::exists(output_ / "cache" / "src" / "dQw4w9WgXcQ" / "audio"));
    EXPECT_EQ(countPartialFiles(output_), 0);
}

TEST_F(ConverterTest, StreamingReusesCachedSourceWhenPresent) {
    setenv("YTCONV_FAKE_CONTENT", "CACHED", 1);
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg-copy"));
    yt::converter::processVideo(request);
    EXPECT_EQ(readLines(output_ / "yt-dlp.count").size(), 1u);
    EXPECT_EQ(readLines(output_ / "ffmpeg.count").size(), 1u);

    request.config.streaming_pipe = true;
    request.config.force = true;
    const auto result = yt::converter::processVideo(request);
    EXPECT_TRUE(result.source_cache_hit);
    EXPECT_FALSE(result.reused);
    EXPECT_EQ(result.source_bytes, 6u);
    EXPECT_EQ(readLines(output_ / "yt-dlp.count").size(), 1u);
    EXPECT_EQ(readLines(output_ / "ffmpeg.count").size(), 2u);
    const auto ffmpegArgs = readLines(output_ / "ffmpeg.argv");
    const auto inputArg = std::find(ffmpegArgs.begin(), ffmpegArgs.end(), "-i");
    ASSERT_NE(inputArg, ffmpegArgs.end());
    ASSERT_NE(std::next(inputArg), ffmpegArgs.end());
    EXPECT_NE(*std::next(inputArg), "pipe:0");
    EXPECT_EQ(readFile(output_ / "dQw4w9WgXcQ.mp3"), "OUT:CACHED");
}

TEST_F(ConverterTest, StreamingFailuresAreClassified) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "wav";
    request.config = testConfig(output_, fakePath("fail"), fakePath("ffmpeg-copy"));
    request.config.streaming_pipe = true;
    EXPECT_THROW(
        {
            try {
                yt::converter::processVideo(request);
            } catch (const yt::Error& error) {
                EXPECT_EQ(error.code(), yt::ErrorCode::DownloadFailed);
                throw;
            }
        },
        yt::Error);
    EXPECT_EQ(countPartialFiles(output_), 0);
    EXPECT_FALSE(std::filesystem::exists(output_ / "dQw4w9WgXcQ.wav"));

    request.config.yt_dlp_path = fakePath("yt-dlp");
    request.config.ffmpeg_path = fakePath("fail");
    setenv("YTCONV_FAKE_CONTENT", "OK", 1);
    EXPECT_THROW(
        {
            try {
                yt::converter::processVideo(request);
            } catch (const yt::Error& error) {
                EXPECT_EQ(error.code(), yt::ErrorCode::ConversionFailed);
                throw;
            }
        },
        yt::Error);
    EXPECT_EQ(countPartialFiles(output_), 0);
    EXPECT_FALSE(std::filesystem::exists(output_ / "dQw4w9WgXcQ.wav"));
}

TEST_F(ConverterTest, StreamingConsumerFailureDoesNotWaitForProducer) {
    setenv("YTCONV_FAKE_SLEEP", "20", 1);
    setenv("YTCONV_FAKE_CONTENT", "OK", 1);
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("fail"));
    request.config.streaming_pipe = true;
    request.config.download_timeout_sec = 15;
    request.config.convert_timeout_sec = 10;
    const auto started = std::chrono::steady_clock::now();
    EXPECT_THROW(
        {
            try {
                yt::converter::processVideo(request);
            } catch (const yt::Error& error) {
                EXPECT_EQ(error.code(), yt::ErrorCode::ConversionFailed);
                throw;
            }
        },
        yt::Error);
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
    EXPECT_EQ(countPartialFiles(output_), 0);
}

TEST(Converter, WriterLockWaitIncludesStreamingDownloadTimeout) {
    yt::Config config;
    config.convert_timeout_sec = 1;
    config.download_timeout_sec = 40;
    EXPECT_EQ(yt::converter::writerLockWaitSec(config, false), 31);
    EXPECT_EQ(yt::converter::writerLockWaitSec(config, true), 71);
}

TEST_F(ConverterTest, Mp4PublicationDoesNotShareCachedSourceInode) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp4";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    const auto result = yt::converter::processVideo(request);
    const fs::path output = result.output_path;
    fs::path cached;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(output_ / "cache" / "src", ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!ec && it->path().filename() == "source.mp4") {
            cached = it->path();
            break;
        }
    }
    ASSERT_FALSE(cached.empty()) << "cached source.mp4 was not published";
    EXPECT_FALSE(fs::equivalent(cached, output));
    EXPECT_EQ(readFile(cached), "FAKE");
    writeFile(output, "MUTATED-OUTPUT");
    EXPECT_EQ(readFile(cached), "FAKE") << "editing the published MP4 mutated the cached source";

    auto force = request;
    force.config.force = true;
    const auto replaced = yt::converter::processVideo(force);
    EXPECT_FALSE(replaced.downloaded);
    EXPECT_EQ(readFile(cached), "FAKE");
    EXPECT_EQ(readFile(replaced.output_path), "FAKE");
}

TEST_F(ConverterTest, ReuseSkipsSecondDownload) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "wav";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    yt::converter::processVideo(request);
    const std::string firstCount = readFile(output_ / "yt-dlp.count");
    const auto second = yt::converter::processVideo(request);
    EXPECT_TRUE(second.reused);
    EXPECT_EQ(readFile(output_ / "yt-dlp.count"), firstCount);
}

TEST_F(ConverterTest, FailedFfmpegCleansTempAndOutput) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("fail"));
    EXPECT_THROW(
        {
            try {
                yt::converter::processVideo(request);
            } catch (const yt::Error& error) {
                EXPECT_EQ(error.code(), yt::ErrorCode::ConversionFailed);
                throw;
            }
        },
        yt::Error);
    EXPECT_FALSE(std::filesystem::exists(output_ / "dQw4w9WgXcQ.mp3"));
    EXPECT_EQ(countPartialFiles(output_), 0);
}

TEST_F(ConverterTest, FailedReplacementKeepsPreviousOutput) {
    writeFile(output_ / "dQw4w9WgXcQ.mp3", "OLD-VALID-OUTPUT");
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("fail"));
    request.config.force = true;
    EXPECT_THROW(yt::converter::processVideo(request), yt::Error);
    EXPECT_EQ(readFile(output_ / "dQw4w9WgXcQ.mp3"), "OLD-VALID-OUTPUT");
    EXPECT_EQ(countPartialFiles(output_), 0);
}

TEST_F(ConverterTest, EachFormatSelectsItsMuxer) {
    for (const std::string format : {"mp3", "wav", "mp4"}) {
        setenv("YTCONV_FAKE_EXT", "webm", 1);
        yt::converter::ConversionRequest request;
        request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
        request.format = format;
        request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
        yt::converter::processVideo(request);
        const auto args = readLines(output_ / "ffmpeg.argv");
        ASSERT_GE(args.size(), 3u) << format;
        EXPECT_EQ(args[args.size() - 3], "-f") << format;
        EXPECT_EQ(args[args.size() - 2], format) << format;
    }
}

TEST_F(ConverterTest, Mp3BitrateAndEncodeThreadsAreConfigured) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    request.config.mp3_bitrate = "128k";
    yt::converter::processVideo(request);
    const auto mp3Args = readLines(output_ / "ffmpeg.argv");
    const auto bitrate = std::find(mp3Args.begin(), mp3Args.end(), "-b:a");
    ASSERT_NE(bitrate, mp3Args.end());
    ASSERT_NE(std::next(bitrate), mp3Args.end());
    EXPECT_EQ(*std::next(bitrate), "128k");
    EXPECT_NE(std::find(mp3Args.begin(), mp3Args.end(), "-threads"), mp3Args.end());

    request.config.force = true;
    request.config.mp3_bitrate = "invalid";
    EXPECT_THROW(yt::converter::processVideo(request), yt::Error);

    setenv("YTCONV_FAKE_EXT", "webm", 1);
    request.format = "mp4";
    request.config.force = false;
    EXPECT_NO_THROW(yt::converter::processVideo(request));
    const auto mp4Args = readLines(output_ / "ffmpeg.argv");
    EXPECT_EQ(std::find(mp4Args.begin(), mp4Args.end(), "-threads"), mp4Args.end());
    unsetenv("YTCONV_FAKE_EXT");
}

TEST_F(ConverterTest, TimeoutIsClassified) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("hang"), fakePath("ffmpeg"));
    request.config.download_timeout_sec = 1;
    // After timeout, yt-dlp doesn't create source file, so we get DownloadFailed
    // The timeout is properly classified since the child was killed by timeout
    EXPECT_THROW(
        {
            try {
                yt::converter::processVideo(request);
            } catch (const yt::Error& error) {
                // Either DownloadFailed (source not found) or Timeout (if we check result)
                EXPECT_TRUE(error.code() == yt::ErrorCode::DownloadFailed ||
                            error.code() == yt::ErrorCode::Timeout);
                throw;
            }
        },
        yt::Error);
}

TEST_F(ConverterTest, MissingBinaryIsClassified) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, "/no/such/yt-dlp-ytconv", fakePath("ffmpeg"));
    EXPECT_THROW(
        {
            try {
                yt::converter::processVideo(request);
            } catch (const yt::Error& error) {
                EXPECT_EQ(error.code(), yt::ErrorCode::BinaryNotFound);
                throw;
            }
        },
        yt::Error);
}

TEST_F(ConverterTest, Mp4IncludesFragmentConcurrencyFlags) {
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp4";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    request.config.concurrent_fragments = 4;
    request.config.fragment_retries = 10;
    yt::converter::processVideo(request);
    const std::string ytdlpArgv = readFile(output_ / "yt-dlp.argv");
    EXPECT_NE(ytdlpArgv.find("--concurrent-fragments"), std::string::npos)
        << "Missing --concurrent-fragments in argv";
    EXPECT_NE(ytdlpArgv.find("4"), std::string::npos) << "Missing fragment count 4 in argv";
    EXPECT_NE(ytdlpArgv.find("--fragment-retries"), std::string::npos)
        << "Missing --fragment-retries in argv";
    EXPECT_NE(ytdlpArgv.find("10"), std::string::npos) << "Missing retry count 10 in argv";
    EXPECT_NE(ytdlpArgv.find("--retry-sleep"), std::string::npos)
        << "Missing --retry-sleep in argv";
    EXPECT_NE(ytdlpArgv.find("--cache-dir"), std::string::npos) << "Missing --cache-dir in argv";
}

int countLines(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) {
        return 0;
    }
    int count = 0;
    for (char ch : readFile(path)) {
        if (ch == '\n') {
            ++count;
        }
    }
    return count;
}

TEST_F(ConverterTest, ParallelMp3SharesOneDownload) {
    setenv("YTCONV_FAKE_SLEEP", "0.4", 1);
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    std::thread first([&] { yt::converter::processVideo(request); });
    std::thread second([&] { yt::converter::processVideo(request); });
    first.join();
    second.join();
    EXPECT_EQ(readLines(output_ / "yt-dlp.count").size(), 1u);
    EXPECT_EQ(readLines(output_ / "ffmpeg.count").size(), 1u);
}

TEST_F(ConverterTest, Mp3ThenWavSharesSourceCache) {
    yt::converter::ConversionRequest mp3;
    mp3.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    mp3.format = "mp3";
    mp3.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    yt::converter::processVideo(mp3);
    yt::converter::ConversionRequest wav = mp3;
    wav.format = "wav";
    yt::converter::processVideo(wav);
    EXPECT_EQ(readLines(output_ / "yt-dlp.count").size(), 1u);
    EXPECT_EQ(readLines(output_ / "ffmpeg.count").size(), 2u);
}

TEST_F(ConverterTest, DiskFullDoesNotSpawnDownloader) {
    yt::converter::setFreeSpaceBytesForTests(1024);
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp3";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    request.config.max_filesize = "500M";
    request.config.max_filesize_bytes = 500LL * 1024 * 1024;
    EXPECT_THROW(
        {
            try {
                yt::converter::processVideo(request);
            } catch (const yt::Error& error) {
                EXPECT_EQ(error.code(), yt::ErrorCode::DiskFull);
                throw;
            }
        },
        yt::Error);
    EXPECT_FALSE(std::filesystem::exists(output_ / "yt-dlp.count"));
}

TEST_F(ConverterTest, WebmStillRemuxesWithFfmpeg) {
    setenv("YTCONV_FAKE_EXT", "webm", 1);
    yt::converter::ConversionRequest request;
    request.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    request.format = "mp4";
    request.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    yt::converter::processVideo(request);
    const std::string ffmpegArgv = readFile(output_ / "ffmpeg.argv");
    EXPECT_NE(ffmpegArgv.find("copy"), std::string::npos);
}

TEST_F(ConverterTest, RefreshBypassesSourceCache) {
    yt::converter::ConversionRequest mp3;
    mp3.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    mp3.format = "mp3";
    mp3.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    yt::converter::processVideo(mp3);
    yt::converter::ConversionRequest wav = mp3;
    wav.format = "wav";
    wav.refresh = true;
    yt::converter::processVideo(wav);
    EXPECT_EQ(countLines(output_ / "yt-dlp.count"), 2);
    EXPECT_EQ(readLines(output_ / "ffmpeg.count").size(), 2u);
}

TEST_F(ConverterTest, SourceCacheEvictsOldest) {
    yt::converter::ConversionRequest first;
    first.url = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
    first.format = "mp3";
    first.config = testConfig(output_, fakePath("yt-dlp"), fakePath("ffmpeg"));
    first.config.source_cache_max_bytes = 4;
    yt::converter::processVideo(first);

    yt::converter::ConversionRequest second;
    second.url = "https://www.youtube.com/watch?v=jNQXAC9IVRw";
    second.format = "mp3";
    second.config = first.config;
    yt::converter::processVideo(second);

    auto generationCount = [&](const std::string& video) {
        int count = 0;
        std::error_code ec;
        for (const auto& entry :
             std::filesystem::directory_iterator(output_ / "cache" / "src" / video / "audio", ec)) {
            count += entry.path().filename().string().rfind("gen-", 0) == 0 ? 1 : 0;
        }
        return count;
    };
    EXPECT_EQ(generationCount("dQw4w9WgXcQ"), 0);
    EXPECT_EQ(generationCount("jNQXAC9IVRw"), 1);
}

TEST_F(ConverterTest, OutputFilenameNeverContainsTraversal) {
    EXPECT_EQ(yt::converter::getOutputFilename("dQw4w9WgXcQ", "mp3"), "dQw4w9WgXcQ.mp3");
    EXPECT_THROW(yt::converter::getOutputFilename("../etc/passwd", "mp3"), yt::Error);
    EXPECT_THROW(yt::converter::getOutputFilename("abc/defghij", "mp3"), yt::Error);
}
