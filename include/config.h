#ifndef YT_CONVERTER_CONFIG_H
#define YT_CONVERTER_CONFIG_H

#include <cstdint>
#include <string>

namespace yt {

struct Config {
    std::string bind = "127.0.0.1";
    int port = 8080;
    std::string log_level = "INFO";
    std::string log_format = "text";
    std::string output_dir = "./output";
    int max_concurrent = 2;
    // Queued plus running conversion operations (not client jobs).
    int queue_depth = 8;
    // Live (queued or running) client job records, including jobs attached to a shared
    // operation. Initial policy values, not benchmark results.
    int max_active_jobs = 256;
    // Retained terminal job snapshots and their lifetime after completion or cancellation.
    int job_history_max = 1024;
    int job_history_ttl_sec = 3600;
    // HTTP request intake (enforced by the request gate in front of the listener).
    int request_read_timeout_sec = 10;
    int max_pending_reads = 32;
    int max_connections = 128;
    int child_timeout_sec = 900;
    int download_timeout_sec = 600;
    int convert_timeout_sec = 300;
    int socket_timeout_sec = 30;
    std::string max_filesize = "500M";
    int64_t max_filesize_bytes = 500 * 1024 * 1024;
    int retries = 2;
    int concurrent_fragments = 4;
    int fragment_retries = 10;
    int max_height = 1080;
    std::string mp3_bitrate = "192k";
    std::string cache_dir;
    int ready_ttl_sec = 60;
    int source_cache_ttl_sec = 86400;
    std::int64_t source_cache_max_bytes = 10LL * 1024 * 1024 * 1024;
    bool sync_conversions = false;
    bool streaming_pipe = false;
    std::string yt_dlp_path = "yt-dlp";
    std::string ffmpeg_path = "ffmpeg";
    std::string api_key;
    bool allow_remote = false;
    bool allow_unauthenticated_localhost = false;
    bool log_urls = false;
    bool force = false;
    bool no_unicode = false;
    bool reuse_completed = true;
};

Config loadConfigFromEnv();
void applyLogConfig(const Config& config);
bool isLoopbackBind(const std::string& bind);
bool isWildcardBind(const std::string& bind);
bool constantTimeEquals(const std::string& left, const std::string& right);
void validateApiConfig(const Config& config);
std::string resolveOutputRoot(const std::string& output_dir);
int64_t parseHumanSize(const std::string& value);
std::string normalizeMp3Bitrate(const std::string& value);

} // namespace yt

#endif // YT_CONVERTER_CONFIG_H
