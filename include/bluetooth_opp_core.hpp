#pragma once
#include <cstddef>
#include <cstdint>

namespace rmb::bluetooth_opp {
inline constexpr std::size_t packet_capacity=1024;
inline constexpr std::uint32_t file_limit=32u*1024*1024;
enum class State { Idle, Connecting, Ready, ConfirmReceive, Receiving,
    Sending, Disconnecting, Complete, Cancelled, Failed };
struct Object {
    char name[80]{};
    char type[64]{};
    std::uint32_t size=0;
    bool size_known=false;
};
// All callbacks run in CPB foreground, never in BTstack's async IRQ.
struct Files {
    void* context=nullptr;
    bool (*open)(void*,const Object&)=nullptr;
    bool (*write)(void*,const std::uint8_t*,std::size_t)=nullptr;
    bool (*commit)(void*)=nullptr;
    void (*abort)(void*)=nullptr;
    bool (*read)(void*,std::uint8_t*,std::size_t)=nullptr;
};
class Core {
public:
    void receive(Files files);
    bool send(Files files,const char* name,std::uint32_t size);
    void connected();
    // Transport closure is successful only after a receiver has committed
    // the object and sent its final PUT response. A sender still requires
    // the peer's OBEX DISCONNECT response before reporting completion.
    void peer_closed();
    // Returns consumed bytes. Stops at a reply/confirmation boundary; caller
    // retains any remainder, including concatenated packets in one frame.
    std::size_t feed(const std::uint8_t* bytes,std::size_t length);
    void approve(bool yes);
    void cancel(const char* reason="CANCELLED");
    void fail(const char* reason);
    void tick(std::uint32_t now);
    void activity(std::uint32_t now) { last_activity_=now; }
    State state() const { return state_; }
    // A setup/service probe can connect and close before offering a file.
    // Keep a partial PUT distinct from such a probe when the transport ends.
    bool receive_started() const {
        return !sender_ && (named_ || typed_ || object_.size_known || opened_ || bytes_ ||
            (used_ && (packet_[0]&0x7f)==0x02));
    }
    const Object& object() const { return object_; }
    std::uint32_t bytes() const { return bytes_; }
    const char* error() const { return error_; }
    const std::uint8_t* output() const { return tx_; }
    std::uint16_t output_size() const { return tx_size_; }
    void sent();
    bool blocked() const { return tx_size_ || state_==State::ConfirmReceive || terminal(); }
    bool terminal() const { return state_==State::Complete || state_==State::Cancelled || state_==State::Failed; }
    static const char* mime(const char* name);
private:
    Files files_{};
    Object object_{};
    State state_=State::Idle;
    const char* error_="READY";
    std::uint8_t packet_[packet_capacity]{},tx_[packet_capacity]{};
    std::uint16_t used_=0,expected_=0,tx_size_=0,peer_max_=packet_capacity;
    std::uint32_t bytes_=0,last_activity_=0,connection_id_=0xffffffffu;
    bool sender_=false,opened_=false,named_=false,typed_=false,final_=false;
    bool headers_sent_=false,end_seen_=false,writing_=false;
    std::uint8_t request_=0;
    std::uint32_t packet_body_=0;
    void reset(Files files,bool sender);
    void parse();
    void receive_put();
    void make_put();
    void make_disconnect();
    void reply(std::uint8_t code);
    void abort_file();
    static void header(void*,std::uint8_t,std::uint16_t,std::uint16_t,const std::uint8_t*,std::uint16_t);
};
// Caller supplies synchronization. Borrowed callback bytes are copied here.
class Frames {
public:
    bool push(const std::uint8_t* data,std::size_t size);
    const std::uint8_t* data() const { return frames_[head_]+offset_; }
    std::size_t size() const { return count_?lengths_[head_]-offset_:0; }
    bool consume(std::size_t size);
    void clear() { head_=tail_=count_=offset_=0; }
    std::size_t count() const { return count_; }
private:
    std::uint8_t frames_[4][packet_capacity]{};
    std::uint16_t lengths_[4]{},offset_=0;
    bool last_[4]{};
    std::uint8_t head_=0,tail_=0,count_=0;
};
}
