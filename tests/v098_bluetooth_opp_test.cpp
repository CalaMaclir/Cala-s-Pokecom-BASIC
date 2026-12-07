#include "bluetooth_opp_core.hpp"
#include <cassert>
#include <cstring>
#include <vector>
#include <array>
#include <cstdio>
using namespace rmb::bluetooth_opp;
namespace {
struct Disk {
    std::vector<std::uint8_t> original{7,8,9},pending,committed,source;
    std::size_t offset=0;
    bool fail_open=false,fail_write=false,fail_commit=false,fail_read=false;
    int opens=0,aborts=0,commits=0;
    Files files() { return {this,
        [](void* p,const Object&) { auto& d=*static_cast<Disk*>(p);++d.opens;return !d.fail_open; },
        [](void* p,const std::uint8_t* b,std::size_t n) { auto& d=*static_cast<Disk*>(p);if(d.fail_write)return false;d.pending.insert(d.pending.end(),b,b+n);return true; },
        [](void* p) { auto& d=*static_cast<Disk*>(p);++d.commits;if(d.fail_commit)return false;d.committed=d.pending;d.original=d.pending;return true; },
        [](void* p) { auto& d=*static_cast<Disk*>(p);++d.aborts;d.pending.clear(); },
        [](void* p,std::uint8_t* b,std::size_t n) { auto& d=*static_cast<Disk*>(p);if(d.fail_read || n>d.source.size()-d.offset)return false;std::memcpy(b,d.source.data()+d.offset,n);d.offset+=n;return true; }}; }
};
using Packet=std::vector<std::uint8_t>;
Packet packet(std::uint8_t code,Packet headers={}) {
    Packet p{code,std::uint8_t((headers.size()+3)>>8),std::uint8_t(headers.size()+3)};
    p.insert(p.end(),headers.begin(),headers.end());return p;
}
void variable(Packet& h,std::uint8_t id,const Packet& b) {
    h.push_back(id);h.push_back((b.size()+3)>>8);h.push_back(b.size()+3);h.insert(h.end(),b.begin(),b.end());
}
Packet put(const char* name,std::uint32_t length,Packet bytes,bool final=true,bool known=true) {
    Packet h,n;
    for(const char* p=name;*p;++p) { n.push_back(0);n.push_back(*p); } n.insert(n.end(),{0,0});
    variable(h,1,n);
    if(known) h.insert(h.end(),{0xc3,std::uint8_t(length>>24),std::uint8_t(length>>16),std::uint8_t(length>>8),std::uint8_t(length)});
    variable(h,final?0x49:0x48,bytes);return packet(final?0x82:2,h);
}
void feed(Core& core,const Packet& p,std::size_t split=0) {
    if(!split)split=p.size();std::size_t pos=0;
    while(pos<p.size()) { const auto n=core.feed(p.data()+pos,std::min(split,p.size()-pos));assert(n);pos+=n; }
}
void connect(Core& core,Disk& d) {
    core.receive(d.files());feed(core,{0x80,0,7,0x10,0,4,0});assert(core.state()==State::Ready);
    assert(core.output()[0]==0xa0);core.sent();
}
void close_receive(Core& core) {
    assert(core.state()==State::Disconnecting && !core.terminal());
    assert(core.output_size()==3 && core.output()[0]==0xa0);core.sent();
    feed(core,packet(0x81,{0xcb,0,0,0,1}));
    assert(core.state()==State::Complete && core.output_size()==3 && core.output()[0]==0xa0);
    core.sent();
}
void final_send_success(Core& core,Disk& disk,bool connection_id=true) {
    disk.source={17};assert(core.send(disk.files(),"A.BAS",1));core.connected();
    assert(core.output()[0]==0x80);core.sent();
    if(connection_id) feed(core,{0xa0,0,12,0x10,0,4,0,0xcb,0,0,0,7});
    else feed(core,{0xa0,0,7,0x10,0,4,0});
    assert(core.state()==State::Sending && core.output()[0]==0x02);core.sent();
    feed(core,packet(0x90));
    assert(core.output()[0]==0x82 && core.bytes()==1);core.sent();
    feed(core,packet(0xa0));
    assert(core.state()==State::Disconnecting && !core.terminal() && core.output()[0]==0x81);
}
void exchange(Core& a,Core& b,std::size_t fragment) {
    for(int guard=0;guard<100000;++guard) {
        if(a.output_size()) {
            Packet p(a.output(),a.output()+a.output_size());a.sent();feed(b,p,fragment);
        }
        if(b.state()==State::ConfirmReceive) b.approve(true);
        if(b.output_size()) {
            Packet p(b.output(),b.output()+b.output_size());b.sent();feed(a,p,fragment);
        }
        if(a.terminal())return;
    }
    assert(false);
}
}
int main() {
    // Every wire split point, UTF-8 BASIC bytes, and minimum/large files.
    const Packet contents{0,255,0xe3,0x81,0x82,'\r','\n'};
    const auto request=put("JAPAN.BAS",contents.size(),contents);
    for(std::size_t split=1;split<=request.size();++split) {
        Core c;Disk d;connect(c,d);feed(c,request,split);
        assert(c.state()==State::ConfirmReceive && !d.opens && d.original==Packet({7,8,9}));
        c.approve(true);assert(c.state()==State::Disconnecting && d.committed==contents && d.commits==1);
        assert(c.output()[0]==0xa0 && !d.aborts);
        close_receive(c);assert(d.commits==1 && !d.aborts);
    }
    for(std::size_t size:{0u,1u,1024u,65536u,3000000u}) {
        Disk source,destination;source.source.resize(size);
        for(std::size_t i=0;i<size;++i) source.source[i]=(i*37+13)&255;
        Core tx,rx;rx.receive(destination.files());assert(tx.send(source.files(),"TEST.BAS",size));tx.connected();
        exchange(tx,rx,17);assert(tx.state()==State::Complete && rx.state()==State::Complete);
        assert(source.source==destination.committed && tx.bytes()==size && rx.bytes()==size);
    }
    // An independent OS-like peer acknowledges PUT, then expects OBEX
    // DISCONNECT before its UI can report a clean file-transfer completion.
    // Closing the underlying RFCOMM link at PUT Success is insufficient.
    for(bool connection_id:{false,true}) {
        Core c;Disk d;final_send_success(c,d,connection_id);
        const Packet expected=connection_id?Packet{0x81,0,8,0xcb,0,0,0,7}:Packet{0x81,0,3};
        assert(Packet(c.output(),c.output()+c.output_size())==expected);
        c.sent();feed(c,connection_id?packet(0xa0,{0xcb,0,0,0,7}):packet(0xa0));
        assert(c.state()==State::Complete);
        assert(d.offset==1 && d.aborts==0);
    }
    for(int failure=0;failure<3;++failure) {
        Core c;Disk d;final_send_success(c,d);
        c.sent();
        if(failure==0) c.peer_closed();
        else if(failure==1) feed(c,packet(0xc0));
        else { c.activity(123);c.tick(30123); }
        assert(c.state()==State::Failed && std::strstr(c.error(),"SENT - SESSION CLOSE"));
        assert(d.offset==1 && !d.aborts && !c.output_size());
    }
    // Receivers also let the client finish its session. A peer may instead
    // close RFCOMM directly after consuming final Success; this is accepted
    // only after the response was sent and never rolls back a committed file.
    for(int completion=0;completion<4;++completion) {
        Core c;Disk d;connect(c,d);feed(c,request);c.approve(true);
        assert(c.state()==State::Disconnecting && d.commits==1 && d.committed==contents);
        if(completion==0) close_receive(c);
        else if(completion==1) { c.sent();c.peer_closed();assert(c.state()==State::Complete); }
        else if(completion==2) { c.peer_closed();assert(c.state()==State::Failed); }
        else { c.sent();c.activity(0xfffffff0u);c.tick(30000u);assert(c.state()==State::Failed); }
        assert(d.committed==contents && d.commits==1 && !d.aborts);
    }
    {
        Core c;Disk d;connect(c,d);feed(c,request);c.approve(true);c.sent();
        // An ABORT after final Success cannot undo an already committed file.
        feed(c,packet(0xff));assert(c.state()==State::Complete && c.output()[0]==0xa0);
        assert(d.committed==contents && !d.aborts);
    }
    {
        Core c;Disk d;connect(c,d);feed(c,request);c.approve(true);c.sent();
        feed(c,packet(0x81));assert(c.state()==State::Complete && c.output_size());
        c.peer_closed();assert(c.state()==State::Failed && !c.output_size());
        assert(d.committed==contents && !d.aborts);
    }
    {
        Core c;Disk d;connect(c,d);feed(c,put("PART.BAS",10,{1,2},false));c.approve(true);c.sent();
        c.peer_closed();assert(c.state()==State::Failed && d.aborts==1 && d.committed.empty());
    }
    {
        Core c;Disk d;connect(c,d);assert(!c.receive_started());
        feed(c,packet(0x81));assert(c.state()==State::Cancelled && !c.receive_started() && !d.opens);
        connect(c,d);feed(c,put("PROBE.BAS",0,{}));assert(c.receive_started());
        c.approve(false);assert(c.receive_started() && !d.opens);
        connect(c,d);const std::uint8_t partial[]={0x02,0,20};
        assert(c.feed(partial,sizeof(partial))==sizeof(partial) && c.receive_started());
        c.peer_closed();assert(c.state()==State::Failed && !d.opens);
    }
    // CONNECT cannot carry object metadata, including an empty body.
    for(const Packet& extra:{Packet{0xc3,0,0,0,0},Packet{0x42,0,4,0},Packet{0x49,0,3}}) {
        Core c;Disk d;c.receive(d.files());Packet p{0x80,0,std::uint8_t(7+extra.size()),0x10,0,4,0};p.insert(p.end(),extra.begin(),extra.end());
        feed(c,p);assert(c.state()==State::Failed && !d.opens);
    }
    // Some peers repeat their CONNECT Connection-ID in later responses.
    {
        Core c;Disk d;d.source={1};assert(c.send(d.files(),"A.BAS",1));c.connected();c.sent();
        feed(c,{0xa0,0,12,0x10,0,4,0,0xcb,0,0,0,7});assert(c.state()==State::Sending);c.sent();
        feed(c,{0x90,0,8,0xcb,0,0,0,7});assert(c.state()==State::Sending && c.output_size());c.sent();
        feed(c,{0xa0,0,8,0xcb,0,0,0,8});assert(c.state()==State::Failed);
    }
    for(int failure=0;failure<4;++failure) {
        Core c;Disk d;connect(c,d);feed(c,request);
        if(failure==0) { c.approve(false);assert(c.state()==State::Cancelled && !d.opens); }
        else {
            d.fail_open=failure==1;d.fail_write=failure==2;d.fail_commit=failure==3;
            c.approve(true);assert(c.state()==State::Failed);
            assert(d.aborts==(failure==1?0:1));
        }
        assert(d.original==Packet({7,8,9}) && d.committed.empty());
    }
    // Independent malformed header/length/name cases must never open disk.
    std::vector<Packet> invalid={
        {0x82,0,2}, {0x82,4,1}, packet(0x82,{1,0,2}),
        put("../BAD.BAS",0,{}),put("DIR/BAD.BAS",0,{}),
        put(".BAD",0,{}),put("SPACE ",0,{}),put("BAD.BAS",file_limit+1,{}),
        put("BAD.BAS",10,{1}),put("BAD.BAS",0,{1}),
        packet(0x82,{1,0,7,0,65,0,66}), // no UTF-16 terminator
        packet(0x82,{1,0,7,0x30,0x42,0,0}),
        packet(0x82,{0x49,0,3}), // missing name
        packet(0x02,{0x49,0,3}), // end without final
        packet(0x82,{0x46,0,3}) // FTP target unsupported
    };
    for(const auto& p:invalid) {
        Core c;Disk d;connect(c,d);
        // Length failures can stop at three bytes without consuming suffix.
        c.feed(p.data(),p.size());assert(c.state()==State::Failed);assert(!d.opens);
    }
    {
        Core c;Disk d;connect(c,d);auto p=put("A.BAS",1,{1});
        Packet duplicate{0xc3,0,0,0,1};p.insert(p.end(),duplicate.begin(),duplicate.end());p[2]=p.size();
        feed(c,p);assert(c.state()==State::Failed && !d.opens);
    }
    {
        Core c;Disk d;connect(c,d);feed(c,put("UNKNOWN.BAS",0,contents,true,false));
        assert(!c.object().size_known);c.approve(true);assert(d.committed==contents);close_receive(c);
    }
    {
        Core c;Disk d;connect(c,d);feed(c,put("PART.BAS",10,{1,2},false));c.approve(true);c.sent();
        assert(c.state()==State::Receiving);c.cancel();assert(d.aborts==1 && d.original==Packet({7,8,9}));
        c.cancel();assert(d.aborts==1);
    }
    {
        Core c;Disk d;connect(c,d);feed(c,put("WAIT.BAS",10,{1,2},false));c.activity(0xfffffff0u);
        c.tick(100);assert(c.state()==State::ConfirmReceive);c.tick(60001u);assert(c.state()==State::Failed && !d.opens);
    }
    {
        Disk d;Core c;assert(c.send(d.files(),"ZERO.BAS",0));c.connected();c.sent();
        feed(c,{0xa0,0,7,0x10,0,0,255});assert(c.output_size()<=255);c.sent();
        feed(c,packet(0x90));assert(c.output_size()<=255);c.sent();feed(c,packet(0xc3));
        assert(c.state()==State::Failed);
    }
    {
        Disk d;d.source={1};d.fail_read=true;Core c;assert(c.send(d.files(),"READ.BAS",1));c.connected();c.sent();
        feed(c,{0xa0,0,7,0x10,0,4,0});c.sent();feed(c,packet(0x90));assert(c.state()==State::Failed);
    }
    // Concatenated requests are retained by the caller at the reply boundary.
    {
        Core c;Disk d;c.receive(d.files());Packet combined{0x80,0,7,0x10,0,4,0};
        combined.insert(combined.end(),request.begin(),request.end());
        assert(c.feed(combined.data(),combined.size())==7);assert(c.feed(combined.data()+7,request.size())==0);
        c.sent();assert(c.feed(combined.data()+7,request.size())==request.size());c.approve(true);
    }
    {
        Frames q;Packet p(1024,23);
        for(int i=0;i<4;++i)assert(q.push(p.data(),p.size()));assert(!q.push(p.data(),p.size()));
        p[0]=99;assert(q.data()[0]==23);assert(!q.consume(511));assert(q.size()==513);
        assert(q.consume(513));assert(q.count()==3);assert(q.push(p.data(),p.size()));
        for(int i=0;i<4;++i)assert(q.consume(q.size()));assert(!q.size());
        assert(!q.push(p.data(),2049));q.clear();
        Packet wire(1700,42);assert(q.push(wire.data(),wire.size()));
        assert(!q.consume(1024) && q.count()==1 && q.size()==676);
        assert(q.consume(676) && !q.count());
    }
    std::puts("OPP bounded protocol/3MB byte oracle/OBEX close/confirmation/fault/queue tests PASS");
}
