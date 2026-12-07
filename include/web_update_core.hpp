#pragma once
#include "sha256.hpp"
#include <cstddef>
#include <cstdint>

namespace rmb::web_update {
constexpr std::size_t max_manifest = 8192;
constexpr std::size_t max_url = 2048;
constexpr std::uint32_t max_uf2 = 8u * 1024u * 1024u;
constexpr unsigned max_redirects = 4;
enum class Channel { Stable, Development };
const char* channel_name(Channel);
const char* manifest_url(Channel);
struct Url { char host[80]{}; char path[max_url]{}; };
// Restricted HTTPS origin set, port 443 only, no credentials/control bytes.
bool parse_url(const char*, Url&);
bool resolve_redirect(const Url&, const char* location, Url&);
bool release_asset_url(const char*, Channel);

using Sink = bool (*)(void*, const std::uint8_t*, std::size_t);
// HTTP/1.1 streaming framing. No whole-response allocation; body never runs
// from a radio callback. Ambiguous framing and truncated responses fail closed.
class Response {
public:
    Response(Sink sink, void* context, std::uint32_t limit);
    bool feed(const std::uint8_t*, std::size_t);
    bool eof();
    bool complete() const { return done_; }
    bool redirect() const;
    bool headers_done() const { return headers_; }
    const char* location() const { return location_; }
    const char* error() const { return error_; }
    unsigned status() const { return status_; }
    std::uint32_t bytes() const { return received_; }
    std::uint32_t length() const { return has_length_ ? length_ : 0; }
private:
    enum class State { Headers, Body, ChunkSize, ChunkData, ChunkCr, ChunkLf, Trailers } state_=State::Headers;
    Sink sink_; void* context_; std::uint32_t limit_;
    char line_[max_url+256]{}, location_[max_url]{};
    std::size_t used_=0, header_bytes_=0;
    std::uint32_t received_=0,length_=0,remaining_=0;
    unsigned status_=0;
    bool has_length_=false,chunked_=false,headers_=false,done_=false,cr_=false;
    bool has_encoding_=false,has_location_=false,discard_line_=false;
    const char* error_=nullptr;
    bool fail(const char*);
    bool line();
    bool discard_long_header();
    bool emit(const std::uint8_t*, std::size_t);
};

struct Version { std::uint32_t parts[3]{}; };
bool parse_version(const char*,Version&);
int compare_version(const Version&,const Version&);
std::int64_t utc_epoch(int year,int month,int day,int hour,int minute,int second,int timezone_minutes);
struct Manifest {
    Channel channel=Channel::Stable;
    char version[32]{},source_sha[41]{},name[160]{},url[512]{};
    std::uint32_t build=0,bytes=0;
    std::uint8_t digest[32]{};
};
struct EncryptedMetadata;
const char* parse_manifest(const char*,std::size_t,Channel,Manifest&,EncryptedMetadata* = nullptr);
enum class Availability { Update, Current, Downgrade, ChannelSwitch, Incompatible };
Availability assess(const Manifest&,const char* current_version,std::uint32_t current_build,Channel current_channel);
const char* availability_name(Availability);
class Integrity {
public:
    explicit Integrity(const Manifest& manifest):manifest_(manifest) {}
    bool feed(const std::uint8_t*,std::size_t);
    const char* finish();
    std::uint32_t bytes() const { return bytes_; }
private:
    const Manifest& manifest_; Sha256 sha_; std::uint32_t bytes_=0;
    bool overflow_=false,finished_=false;
};
// Monotonic budget shared by the real transport and failure-injection tests.
class Deadline {
public:
    explicit Deadline(std::uint32_t now):start_(now),activity_(now) {}
    void activity(std::uint32_t now) { activity_=now; }
    bool expired(std::uint32_t now) const { return now-start_>=600000u || now-activity_>=30000u; }
private:
    std::uint32_t start_,activity_;
};
}

