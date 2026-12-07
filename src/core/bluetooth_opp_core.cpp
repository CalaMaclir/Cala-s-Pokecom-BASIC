#include "bluetooth_opp_core.hpp"
#include "file_path.hpp"
#include "program_file_guard.hpp"
#include <algorithm>
#include <cstring>
#include "classic/obex_parser.h"
#include "classic/obex_message_builder.h"

namespace rmb::bluetooth_opp {
namespace {
constexpr std::uint8_t connect=0x80,put=0x02,disconnect=0x81,abort=0xff;
constexpr std::uint8_t success=0xa0,cont=0x90,bad=0xc0,forbidden=0xc3;
std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0])<<24)|(std::uint32_t(p[1])<<16)|(std::uint32_t(p[2])<<8)|p[3];
}
bool extension(const char* name,const char* suffix) {
    const auto a=std::strlen(name),b=std::strlen(suffix);
    return a>=b && program_files::equal(name+a-b,suffix);
}
}
const char* Core::mime(const char* name) {
    if(extension(name,".BAS") || extension(name,".TXT")) return "text/plain";
    if(extension(name,".BMP")) return "image/bmp";
    return "application/octet-stream";
}
void Core::reset(Files files,bool sender) {
    abort_file();files_=files;object_={};state_=State::Connecting;error_="READY";
    used_=expected_=tx_size_=0;peer_max_=packet_capacity;bytes_=last_activity_=0;
    connection_id_=0xffffffffu;sender_=sender;opened_=named_=typed_=final_=false;
    headers_sent_=end_seen_=writing_=false;request_=0;packet_body_=0;
}
void Core::receive(Files files) { reset(files,false); }
bool Core::send(Files files,const char* name,std::uint32_t size) {
    reset(files,true);
    if(!name || !(file_paths::valid_relative(name) && !std::strchr(name,'/')) || std::strlen(name)>=sizeof(object_.name) || size>file_limit) {
        fail("BAD NAME / FILE OVER 32MiB");return false;
    }
    std::memcpy(object_.name,name,std::strlen(name)+1);
    std::strcpy(object_.type,mime(name));object_.size=size;object_.size_known=true;
    return true;
}
void Core::connected() {
    if(sender_) {
        obex_message_builder_request_create_connect(tx_,sizeof(tx_),0x10,0,packet_capacity);
        tx_size_=obex_message_builder_get_message_length(tx_);request_=connect;
    }
}
void Core::peer_closed() {
    if(terminal()) {
        if(!sender_ && state_==State::Complete && tx_size_) {
            tx_size_=0;fail("SAVED - SESSION CLOSE UNCONFIRMED");
        }
        return;
    }
    if(!sender_ && state_==State::Disconnecting && !tx_size_) {
        state_=State::Complete;error_="RECEIVE COMPLETE - SAVED";
        return;
    }
    const bool closing=state_==State::Disconnecting;
    tx_size_=0;
    fail(closing?(sender_?"SENT - SESSION CLOSE UNCONFIRMED":"SAVED - PEER COMPLETION UNCONFIRMED"):
         "LINK LOST - COMPLETION UNCONFIRMED");
}
void Core::abort_file() {
    if(opened_ && files_.abort) files_.abort(files_.context);
    opened_=false;
}
void Core::fail(const char* reason) { abort_file();state_=State::Failed;error_=reason; }
void Core::cancel(const char* reason) { abort_file();state_=State::Cancelled;error_=reason;tx_size_=0; }
void Core::tick(std::uint32_t now) {
    if(!terminal() && state_!=State::Idle && std::uint32_t(now-last_activity_)>=
       (state_==State::ConfirmReceive?60000u:30000u)) {
        const bool closing=state_==State::Disconnecting;
        tx_size_=0;
        fail(closing?(sender_?"SENT - SESSION CLOSE UNCONFIRMED":"SAVED - SESSION CLOSE UNCONFIRMED"):
             "TRANSFER TIMEOUT");
    }
}
void Core::reply(std::uint8_t code) {
    obex_message_builder_response_create_general(tx_,sizeof(tx_),code);
    tx_size_=obex_message_builder_get_message_length(tx_);
}
std::size_t Core::feed(const std::uint8_t* data,std::size_t size) {
    if(blocked() || !data) return 0;
    std::size_t consumed=0;
    while(consumed<size) {
        packet_[used_++]=data[consumed++];
        if(used_==3) {
            expected_=std::uint16_t((packet_[1]<<8)|packet_[2]);
            if(expected_<3 || expected_>sizeof(packet_)) { fail("BAD OBEX PACKET LENGTH");reply(bad);break; }
        }
        if(expected_ && used_==expected_) { parse();used_=expected_=0;break; }
    }
    return consumed;
}
void Core::header(void* context,std::uint8_t id,std::uint16_t total,std::uint16_t offset,
                  const std::uint8_t* data,std::uint16_t size) {
    auto& c=*static_cast<Core*>(context);
    if(c.state_==State::Failed) return;
    // Parsing a complete bounded packet makes each header value contiguous.
    if(offset || size!=total) { c.fail("INCOMPLETE OBEX HEADER");return; }
    if(c.writing_) {
        if((id==0x48 || id==0x49) && size &&
           (!c.files_.write || !c.files_.write(c.files_.context,data,size))) c.fail("SD WRITE ERROR");
        return;
    }
    if(c.sender_) {
        if(id==0xcb) {
            if(total!=4 || (c.connection_id_!=0xffffffffu && c.connection_id_!=be32(data))) c.fail("BAD CONNECTION ID");
            else c.connection_id_=be32(data);
        }
        return;
    }
    switch(id) {
    case 0x01: {
        if(c.named_ || total<4 || (total&1) || total>sizeof(c.object_.name)*2 ||
           data[total-2] || data[total-1]) { c.fail("BAD / DUPLICATE FILE NAME");break; }
        for(unsigned i=0;i<total/2u-1u;++i) {
            if(data[i*2] || !data[i*2+1] || data[i*2+1]>126) { c.fail("ASCII FILE NAME REQUIRED");return; }
            c.object_.name[i]=char(data[i*2+1]);
        }
        c.object_.name[total/2-1]=0;
        if(!(file_paths::valid_relative(c.object_.name) && !std::strchr(c.object_.name,'/'))) { c.fail("INVALID FILE NAME");break; }
        c.named_=true;break;
    }
    case 0x42:
        if(c.typed_ || !total || total>sizeof(c.object_.type) || data[total-1]) {
            c.fail("BAD / DUPLICATE MIME TYPE");break;
        }
        for(unsigned i=0;i+1<total;++i) if(data[i]<32 || data[i]>126) { c.fail("BAD MIME TYPE");return; }
        std::memcpy(c.object_.type,data,total);c.typed_=true;break;
    case 0xc3:
        if(total!=4 || c.object_.size_known) { c.fail("DUPLICATE / BAD FILE LENGTH");break; }
        c.object_.size=be32(data);c.object_.size_known=true;
        if(c.object_.size>file_limit) c.fail("FILE OVER 32MiB");
        break;
    case 0x48: case 0x49:
        if(c.end_seen_ || total>file_limit-c.bytes_ || total>file_limit-c.bytes_-c.packet_body_) {
            c.fail("EXCESS / LATE BODY DATA");break;
        }
        c.packet_body_+=total;c.end_seen_=id==0x49;
        break;
    case 0x46: case 0x4d: case 0x4e: case 0x97: case 0x98:
        c.fail("UNSUPPORTED OBEX OPTION");break;
    default: break; // Parser still validates unknown header lengths.
    }
}
void Core::parse() {
    obex_parser_t parser;
    packet_body_=0;end_seen_=false;
    if(sender_) obex_parser_init_for_response(&parser,request_,header,this);
    else obex_parser_init_for_request(&parser,header,this);
    const auto result=obex_parser_process_data(&parser,packet_,used_);
    if(result!=OBEX_PARSER_OBJECT_STATE_COMPLETE) fail("MALFORMED OBEX HEADER");
    // The pinned SDK deliberately skips callbacks for empty byte-sequence
    // headers. Walk only already validated header boundaries to report those
    // values (notably the legal zero-byte End-of-Body) to the same handler.
    if(result==OBEX_PARSER_OBJECT_STATE_COMPLETE) {
        std::size_t at=(sender_?request_==connect:packet_[0]==connect)?7:3;
        while(at<used_) {
            const auto id=packet_[at];std::size_t length;
            if((id>>6)<2) {
                if(used_-at<3) { fail("MALFORMED OBEX HEADER");break; }
                length=(packet_[at+1]<<8)|packet_[at+2];
                if(length<3 || length>used_-at) { fail("MALFORMED OBEX HEADER");break; }
                if(length==3) header(this,id,0,0,packet_+at+3,0);
            } else length=(id>>6)==2?2:5;
            if(length>used_-at) { fail("MALFORMED OBEX HEADER");break; }
            at+=length;
        }
    }
    if(state_==State::Failed) { if(!sender_) reply(bad);return; }
    obex_parser_operation_info_t info{};obex_parser_get_operation_info(&parser,&info);
    if(sender_) {
        if(request_==connect) {
            if(info.response_code!=success || info.obex_version_number!=0x10 || info.flags || info.max_packet_length<255) {
                fail("PEER REJECTED CONNECT");return;
            }
            peer_max_=std::min<std::uint16_t>(packet_capacity,info.max_packet_length);
            state_=State::Sending;make_put();
        } else if(request_==disconnect) {
            if(info.response_code==success) { state_=State::Complete;error_="SEND COMPLETE - PEER CONFIRMED"; }
            else fail("SENT - SESSION CLOSE REJECTED");
        } else if(info.response_code==(final_?success:cont)) {
            if(final_) make_disconnect();
            else make_put();
        } else fail("PEER REJECTED / COMPLETION UNCONFIRMED");
        return;
    }
    const auto opcode=packet_[0];
    if(opcode==connect && state_==State::Connecting) {
        if(info.obex_version_number!=0x10 || info.flags || info.max_packet_length<255 ||
           named_ || typed_ || object_.size_known || end_seen_ || packet_body_) {
            fail("BAD OBEX CONNECT");reply(bad);return;
        }
        peer_max_=std::min<std::uint16_t>(packet_capacity,info.max_packet_length);
        obex_message_builder_response_create_connect(tx_,sizeof(tx_),0x10,0,packet_capacity,1);
        tx_size_=obex_message_builder_get_message_length(tx_);state_=State::Ready;
    } else if(opcode==abort || opcode==disconnect) {
        // A saved object is independent of how the OBEX session is closed.
        // Accept its client's final DISCONNECT instead of treating successful
        // receipt as cancellation or closing the transport before this reply.
        if(state_==State::Disconnecting) { state_=State::Complete;error_="RECEIVE COMPLETE - SAVED"; }
        else cancel(opcode==abort?"PEER CANCELLED":"PEER DISCONNECTED");
        reply(success);
    } else if((opcode&0x7f)==put && (state_==State::Ready || state_==State::Receiving)) {
        final_=(opcode&0x80)!=0;
        if(!named_ || (object_.size_known && (bytes_>object_.size || packet_body_>object_.size-bytes_)) ||
           (end_seen_&&!final_) || (final_&&!end_seen_) ||
           (final_ && object_.size_known && bytes_+packet_body_!=object_.size)) {
            fail("MISSING NAME / BODY / LENGTH MISMATCH");reply(bad);return;
        }
        if(!opened_) state_=State::ConfirmReceive;
        else receive_put();
    } else { fail("UNSUPPORTED / UNEXPECTED OBEX REQUEST");reply(bad); }
}
void Core::approve(bool yes) {
    if(state_!=State::ConfirmReceive) return;
    if(!yes) { cancel("RECEIVE DECLINED");reply(forbidden);return; }
    if(!files_.open || !files_.open(files_.context,object_)) { fail("CANNOT OPEN RECEIVE FILE");reply(forbidden);return; }
    opened_=true;receive_put();
}
void Core::receive_put() {
    // feed reset used_ after parse, but packet's declared length remains intact.
    const auto length=std::uint16_t((packet_[1]<<8)|packet_[2]);
    obex_parser_t parser;writing_=true;
    obex_parser_init_for_request(&parser,header,this);
    obex_parser_process_data(&parser,packet_,length);writing_=false;
    if(state_==State::Failed) { reply(0xd0);return; }
    bytes_+=packet_body_;
    if(final_) {
        if(!files_.commit || !files_.commit(files_.context)) { fail("SD COMMIT ERROR");reply(0xd0);return; }
        opened_=false;state_=State::Disconnecting;error_="SAVED - CLOSING OBEX SESSION";reply(success);
    } else { state_=State::Receiving;reply(cont); }
}
void Core::make_put() {
    // The SDK PUT helper mandates Connection ID even when the peer omitted it.
    // Use its general packet/header builders for the valid ID-less OPP case.
    obex_message_builder_response_create_general(tx_,peer_max_,put);
    if(connection_id_!=0xffffffffu) obex_message_builder_header_add_word(tx_,peer_max_,0xcb,connection_id_);
    if(!headers_sent_) {
        if(obex_message_builder_header_add_name(tx_,peer_max_,object_.name) ||
           obex_message_builder_header_add_type(tx_,peer_max_,object_.type) ||
           obex_message_builder_header_add_length(tx_,peer_max_,object_.size)) {
            tx_size_=0;fail("PEER PACKET TOO SMALL FOR NAME");return;
        }
        headers_sent_=true;
        // Metadata-only PUT leaves room for long names at the OBEX minimum MTU.
        request_=put;final_=false;tx_size_=obex_message_builder_get_message_length(tx_);return;
    }
    const auto header_size=obex_message_builder_get_message_length(tx_);
    const auto size=std::min<std::uint32_t>(object_.size-bytes_,peer_max_-header_size-3);
    if(size && (!files_.read || !files_.read(files_.context,packet_,size))) { fail("SD READ ERROR / CHANGED FILE");return; }
    final_=bytes_+size==object_.size;
    if(obex_message_builder_header_add_variable(tx_,peer_max_,final_?0x49:0x48,packet_,size)) { fail("OBEX BUILD ERROR");return; }
    obex_message_builder_set_final_bit(tx_,peer_max_,final_);
    tx_size_=obex_message_builder_get_message_length(tx_);request_=put;bytes_+=size;
}
void Core::make_disconnect() {
    // As with PUT, Connection ID is present only when CONNECT supplied one.
    obex_message_builder_response_create_general(tx_,peer_max_,disconnect);
    if(connection_id_!=0xffffffffu) obex_message_builder_header_add_word(tx_,peer_max_,0xcb,connection_id_);
    tx_size_=obex_message_builder_get_message_length(tx_);request_=disconnect;
    state_=State::Disconnecting;error_="SENT - CLOSING OBEX SESSION";
}
void Core::sent() { tx_size_=0; }
bool Frames::push(const std::uint8_t* data,std::size_t size) {
    // Outgoing RFCOMM channels negotiate the SDK's ACL-derived MTU, which
    // may exceed the 1KiB OBEX packet limit. Split one borrowed wire frame
    // into queue slots and return exactly one credit after its final slot.
    const auto slots=(size+packet_capacity-1)/packet_capacity;
    if(!data || !size || size>2048 || slots>4u-count_) return false;
    while(size) {
        const auto n=std::min(size,packet_capacity);
        std::memcpy(frames_[tail_],data,n);lengths_[tail_]=n;last_[tail_]=size==n;
        tail_=(tail_+1)%4;++count_;data+=n;size-=n;
    }
    return true;
}
bool Frames::consume(std::size_t size) {
    if(!count_ || size>this->size()) return false;
    offset_+=size;
    if(offset_!=lengths_[head_]) return false;
    const bool drained=last_[head_];head_=(head_+1)%4;--count_;offset_=0;return drained;
}
static_assert(sizeof(Core)<2400,"OPP core must remain bounded");
static_assert(sizeof(Frames)<4200,"OPP IRQ queue must remain bounded");
}
