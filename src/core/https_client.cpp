#include "https_client.hpp"
#include <cstdio>
#include <cstring>
#include <new>

namespace rmb::web_update {
HttpsTransfer::HttpsTransfer(SecureStream& stream,Sink sink,void* context,std::uint32_t limit,std::uint32_t now)
    :stream_(stream),sink_(sink),context_(context),limit_(limit),deadline_(now),start_(now),connect_start_(now) {}
HttpsTransfer::~HttpsTransfer() {stream_.close();}
bool HttpsTransfer::finish(const char* error) {
    // Response errors are static literals; they remain valid after reset.
    error_=error;done_=true;stream_.close();return false;
}
bool HttpsTransfer::open(std::uint32_t now) {
    ready_=false;sent_=0;connect_start_=now;
    response_.reset(new(std::nothrow) Response(sink_,context_,limit_));
    if(!response_)return finish("HTTP MEMORY UNAVAILABLE");
    const int size=std::snprintf(request_,sizeof(request_),
        "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: CPB-Web-Update/1\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",url_.path,url_.host);
    if(size<0 || std::size_t(size)>=sizeof(request_))return finish("REQUEST TOO LARGE");
    request_size_=static_cast<std::size_t>(size);
    if(!stream_.open(url_.host))return finish(stream_.error());
    return true;
}
bool HttpsTransfer::begin(const char* url,std::uint32_t now) {
    if(begun_)return false;
    begun_=true;
    if(!parse_url(url,url_))return finish("UNTRUSTED HTTPS URL");
    return open(now);
}
bool HttpsTransfer::poll(std::uint32_t now,bool cancel) {
    progress_=false;
    if(done_)return false;
    ++stats_.polls;
    if(cancel)return finish("CANCELLED");
    if(!begun_)return finish("HTTP NOT STARTED");
    stats_.elapsed_ms=now-start_;
    if(deadline_.expired(now))return finish("HTTPS TIMEOUT");
    const auto state=stream_.poll();
    if(state==StreamState::Failed)return finish(stream_.error());
    if(state==StreamState::Connecting)return true;
    if(!ready_) {ready_=true;stats_.connection_ms+=now-connect_start_;}
    if(sent_<request_size_) {
        if(state!=StreamState::Ready)return finish("CONNECTION CLOSED DURING REQUEST");
        const auto count=stream_.write(reinterpret_cast<const std::uint8_t*>(request_)+sent_,request_size_-sent_);
        if(count<0)return finish(stream_.error());
        if(count) {progress_=true;sent_+=static_cast<std::size_t>(count);deadline_.activity(now);}
        if(sent_<request_size_)return true;
    }
    const int count=stream_.read(buffer_,sizeof(buffer_));
    if(count<0)return finish(stream_.error());
    if(count) {
        progress_=true;
        deadline_.activity(now);
        if(!response_->feed(buffer_,static_cast<std::size_t>(count)))return finish(response_->error());
    } else {
        ++stats_.empty_reads;
        if(state==StreamState::Closed && !response_->eof())return finish(response_->error());
    }
    stats_.bytes=response_->bytes();stats_.length=response_->length();
    if(!response_->complete())return true;
    if(response_->redirect()) {
        if(++stats_.redirects>max_redirects)return finish("TOO MANY REDIRECTS");
        if(!resolve_redirect(url_,response_->location(),next_))return finish("UNTRUSTED REDIRECT");
        stream_.close();url_=next_;return open(now);
    }
    return finish(nullptr);
}
}
