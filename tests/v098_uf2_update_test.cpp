#include "uf2_update.hpp"
#include "firmware_update.hpp"
#include "update_progress.hpp"
#include <array>
#include <vector>
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace rmb::uf2_update;
namespace {
using Block=std::array<std::uint8_t,512>;
void word(Block& b,unsigned at,std::uint32_t value) {for(unsigned i=0;i<4;++i)b[at+i]=static_cast<std::uint8_t>(value>>(8*i));}
struct Model {
    std::vector<Block> file;
    std::vector<std::uint8_t> flash=std::vector<std::uint8_t>(8192,0x5a);
    std::vector<std::uint32_t> erased;
    std::vector<std::array<std::uint32_t,3>> progress;
    std::vector<std::array<std::uint32_t,2>> inspection;
    rmb::update_progress::Display* display=nullptr;
    int fail_read=-1,cancel_after=-1;bool cancelled=false,fail_erase=false,fail_program=false,fail_verify=false;
};
bool read(void* ptr,std::uint32_t index,std::uint8_t out[512]) {
    auto& m=*static_cast<Model*>(ptr);if(m.cancelled || index>=m.file.size() || int(index)==m.fail_read)return false;
    std::memcpy(out,m.file[index].data(),512);return true;
}
void inspected(void* ptr,std::uint32_t done,std::uint32_t total) {
    auto& m=*static_cast<Model*>(ptr);
    assert(total==m.file.size() && done<=total);
    if(m.inspection.empty())assert(done==0);
    else assert(done==m.inspection.back()[0]+1);
    m.inspection.push_back({done,total});
    if(int(done)==m.cancel_after)m.cancelled=true;
}
Model candidate(unsigned count=17) {
    Model m;m.file.resize(count);
    for(unsigned i=0;i<count;++i) {
        auto& b=m.file[i];word(b,0,0x0a324655);word(b,4,0x9e5d5157);word(b,8,0x2000);
        word(b,12,flash_base+i*256);word(b,16,256);word(b,20,i);word(b,24,count);word(b,28,arm_family);word(b,508,0x0ab16f30);
        for(unsigned at=32;at<288;++at)b[at]=static_cast<std::uint8_t>(i*19+at);
    }
    word(m.file[0],32,0x20082000);word(m.file[0],36,flash_base+0x101);
    Identity id{"CPB-SDUPDATE-V1","CPB-Pico2W","0.98","1000",flash_bytes,0};
    id.marker[15]=static_cast<char>(0xa5);
    // Identity spans two payloads; its meaning is independent of the filename.
    std::memcpy(m.file[1].data()+260,&id,28);std::memcpy(m.file[2].data()+32,reinterpret_cast<std::uint8_t*>(&id)+28,sizeof(id)-28);
    return m;
}
Writer writer(Model& m) {
    return {&m,read,
        [](void* p,std::uint32_t off,std::size_t n) {
            auto& v=*static_cast<Model*>(p);if(v.fail_erase)return false;
            assert(off%4096==0&&n==4096);for(auto previous:v.erased)assert(previous!=off);
            v.erased.push_back(off);std::memset(v.flash.data()+off,255,n);return true;
        },
        [](void* p,std::uint32_t off,const std::uint8_t* data,std::size_t n) {
            auto& v=*static_cast<Model*>(p);if(v.fail_program)return false;
            std::memcpy(v.flash.data()+off,data,n);return true;
        },
        [](void* p,std::uint32_t off,const std::uint8_t* data,std::size_t n) {
            auto& v=*static_cast<Model*>(p);return !v.fail_verify&&!std::memcmp(v.flash.data()+off,data,n);
        },
        [](void* p,std::uint32_t written,std::uint32_t verified,std::uint32_t total) {
            auto& v=*static_cast<Model*>(p);
            assert(verified<=written && written<=total);
            if(!v.progress.empty())assert(written>=v.progress.back()[0] && verified>=v.progress.back()[1]);
            v.progress.push_back({written,verified,total});
            if(v.display)rmb::update_progress::render(*v.display,written,verified,total);
        }};
}
// Independent ILI9488 transport model; the production RAM renderer emits all
// commands and scanlines. Nothing in this seam duplicates its drawing logic.
struct Panel {
    std::vector<std::uint32_t> pixels=std::vector<std::uint32_t>(320*320,0x010203);
    unsigned command=0;int x0=0,x1=0,y0=0,y1=0,offset=0,calls=0;bool fail=false;
    static bool send(void* context,bool data,const std::uint8_t* bytes,std::size_t size) {
        auto& p=*static_cast<Panel*>(context);++p.calls;if(p.fail)return false;
        if(!data){assert(size==1);p.command=bytes[0];p.offset=0;return true;}
        if(p.command==0x2a || p.command==0x2b) {
            assert(size==4);const int first=(bytes[0]<<8)|bytes[1],last=(bytes[2]<<8)|bytes[3];
            assert(first>=0 && last>=first && last<320);
            if(p.command==0x2a){p.x0=first;p.x1=last;}else{p.y0=first;p.y1=last;}
        } else {
            assert(p.command==0x2c && size%3==0);
            for(std::size_t at=0;at<size;at+=3) {
                const int x=p.x0+p.offset%(p.x1-p.x0+1),y=p.y0+p.offset/(p.x1-p.x0+1);
                assert(y<=p.y1);p.pixels[y*320+x]=(bytes[at]<<16)|(bytes[at+1]<<8)|bytes[at+2];++p.offset;
            }
        }
        return true;
    }
};
}
int main(int argc,char** argv) {
    {
        Plan plan;std::vector<std::uint32_t> sums(max_blocks);
        auto safe=candidate(rmb::firmware_flash::image_limit/payload_bytes);
        assert(!inspect(read,&safe,safe.file.size()*512,plan,sums.data(),sums.size()));
        assert(plan.erase_bytes==rmb::firmware_flash::image_limit);
        auto overlap=candidate(rmb::firmware_flash::image_limit/payload_bytes+1);
        assert(inspect(read,&overlap,overlap.file.size()*512,plan,sums.data(),sums.size()));
        assert(overlap.erased.empty());
        Workspace work;plan.blocks=rmb::firmware_flash::image_limit/payload_bytes+1;
        plan.erase_bytes=rmb::firmware_flash::image_limit+sector_bytes;
        assert(write(plan,sums.data(),work,writer(overlap))==WriteResult::InvalidPlan);
        assert(overlap.erased.empty() && overlap.progress.empty());
        plan.blocks=1;plan.erase_bytes=sector_bytes*2;
        assert(write(plan,sums.data(),work,writer(overlap))==WriteResult::InvalidPlan);
    }
    using rmb::firmware_update::Confirmation;using rmb::firmware_update::Decision;
    Confirmation cancel;assert(!cancel.update_selected());
    assert(cancel.process(13,false,true)==Decision::Pending && !cancel.update_selected());
    assert(cancel.process(13,false,false)==Decision::Cancel);
    Confirmation confirm;assert(confirm.process(0xb6,false,false)==Decision::Pending && confirm.update_selected());
    assert(confirm.process(13,false,true)==Decision::Pending);
    assert(confirm.process(13,false,false)==Decision::Update);
    assert(confirm.process(13,false,true)==Decision::Pending);
    for(int back:{0xb1,27,8,127}) {
        Confirmation escaped;escaped.process(0xb6,false,false);
        assert(escaped.process(back,false,false)==Decision::Cancel);
    }
    Confirmation navigation;navigation.process(0xb6,true,false);
    assert(navigation.update_selected());navigation.process(0xb5,false,true);
    assert(!navigation.update_selected() && navigation.process(10,false,false)==Decision::Cancel);
    // Selecting Check UF2 in the first dialog cannot carry its selection or
    // held Enter into the fresh post-check Cancel/Update confirmation.
    Confirmation before_check;
    before_check.process(0xb6,false,false);
    assert(before_check.process(13,false,false)==Decision::Update);
    Confirmation after_check;
    assert(!after_check.update_selected());
    assert(after_check.process(13,false,true)==Decision::Pending);
    assert(after_check.process(13,false,false)==Decision::Cancel);
    using rmb::firmware_update::CheckProgress;using rmb::firmware_update::CheckStage;
    CheckProgress check;char bar[32];
    assert(check.advance(CheckStage::Contents,0,200));check.bar(bar,sizeof(bar));
    assert(!std::strcmp(bar,"[....................]   0%"));
    assert(!std::strcmp(check.label(),"1/3  UF2 CONTENTS"));
    assert(!check.advance(CheckStage::Contents,1,200)); // throttle below 1%
    assert(check.advance(CheckStage::Contents,100,200));check.bar(bar,sizeof(bar));
    assert(!std::strcmp(bar,"[##########..........]  50%"));
    assert(check.advance(CheckStage::Contents,200,200));check.bar(bar,sizeof(bar));
    assert(!std::strcmp(bar,"[####################] 100%"));
    assert(!check.advance(CheckStage::Contents,200,200));
    assert(!check.advance(CheckStage::Map,0,0) && !check.advance(CheckStage::Map,201,200));
    assert(check.advance(CheckStage::Map,0,17));check.bar(bar,sizeof(bar));
    assert(!std::strcmp(bar,"[....................]   0%"));
    assert(!std::strcmp(check.label(),"2/3  SD READ PREPARATION"));
    assert(check.advance(CheckStage::Readback,UINT32_MAX,UINT32_MAX));check.bar(bar,sizeof(bar));
    assert(!std::strcmp(bar,"[####################] 100%")); // no percent overflow
    assert(!std::strcmp(check.label(),"3/3  SD READBACK CHECK"));
    char bounded[5]{'x','x','x','x','y'};check.bar(bounded,4);
    assert(!std::strcmp(bounded,"[##") && bounded[4]=='y');
    Panel panel;rmb::update_progress::Display display;
    rmb::update_progress::initialize(display,&panel,Panel::send);
    rmb::update_progress::render(display,0,0,8192);
    assert(display.enabled && display.written==0 && display.verified==0);
    assert(panel.pixels[132*320+24]==0x203040 && panel.pixels[188*320+295]==0x203040);
    const int first_calls=panel.calls;rmb::update_progress::render(display,0,0,8192);assert(panel.calls==first_calls);
    rmb::update_progress::render(display,4096,0,8192);
    assert(display.written==50 && display.verified==0);
    for(int x=24;x<296;++x)assert(panel.pixels[132*320+x]==(x<160?0x40a0ffu:0x203040u));
    rmb::update_progress::render(display,8192,8192,8192);
    assert(display.written==100 && display.verified==100);
    for(int x=24;x<296;++x)assert(panel.pixels[188*320+x]==0x00e080);
    assert(panel.pixels[112*320+262]==0xffffff); // first digit of 100 is a 1
    assert(panel.pixels[112*320+260]==0 && panel.pixels[112*320+267]==0xffffff); // next digit 0
    assert(panel.pixels[0]==0x010203 && panel.pixels[200*320+24]==0x010203);
    Panel disconnected;disconnected.fail=true;rmb::update_progress::Display absent;
    rmb::update_progress::initialize(absent,&disconnected,Panel::send);
    rmb::update_progress::render(absent,0,0,8192);assert(!absent.enabled && disconnected.calls==1);
    rmb::update_progress::render(absent,8192,8192,8192);assert(disconnected.calls==1);
    // PicoCalc Escape is 0xb1; Serial Escape is 27. Neither can confirm update.
    for(int back:{0xb1,27,8,127})assert(rmb::firmware_update::is_back(back));
    assert(!rmb::firmware_update::is_back(13)&&!rmb::firmware_update::is_back(10));
    std::array<std::uint32_t,max_blocks> crcs{};Plan plan;Workspace work;
    auto m=candidate();assert(!inspect(read,&m,m.file.size()*512,plan,crcs.data(),crcs.size(),inspected));
    assert(m.inspection.size()==m.file.size()+1 && m.inspection.back()[0]==m.file.size());
    assert(plan.blocks==17&&plan.erase_bytes==8192&&plan.explicit_identity);
    assert(!std::strcmp(plan.version,"0.98")&&!std::strcmp(plan.build,"1000"));
    assert(write(plan,crcs.data(),work,writer(m))==WriteResult::Success);
    assert((m.progress==std::vector<std::array<std::uint32_t,3>>{{0,0,8192},{4096,0,8192},{4096,4096,8192},{8192,4096,8192},{8192,8192,8192}}));
    for(unsigned i=0;i<17;++i)assert(!std::memcmp(m.flash.data()+i*256,m.file[i].data()+32,256));
    for(unsigned i=17*256;i<8192;++i)assert(m.flash[i]==255);
    auto reject=[&](Model bad,std::uint64_t bytes=0) {
        const auto before=bad.flash;
        bad.inspection.clear();
        assert(inspect(read,&bad,bytes?bytes:bad.file.size()*512,plan,crcs.data(),crcs.size(),inspected));
        assert(bad.inspection.empty() || bad.inspection.back()[0]<bad.file.size());
        assert(bad.flash==before&&bad.erased.empty());
    };
    for(auto field:{0u,4u,508u}) {auto b=candidate();b.file[3][field]^=1;reject(b);}
    auto last_bad=candidate();last_bad.file.back()[508]^=1;reject(last_bad);
    for(auto change:std::vector<std::pair<unsigned,std::uint32_t>>{{8,0},{28,0xe48bff56},{16,512},{12,0x10400000},{20,2},{24,18}}) {
        auto b=candidate();word(b.file[3],change.first,change.second);reject(b);
    }
    auto missing=candidate();missing.file.pop_back();reject(missing);
    auto prefixed=candidate();Block metadata{};
    word(metadata,0,0x0a324655);word(metadata,4,0x9e5d5157);word(metadata,508,0x0ab16f30);
    word(metadata,8,0xa000);word(metadata,12,0x10ffff00);word(metadata,16,256);word(metadata,24,2);word(metadata,28,0xe48bff57);
    std::fill(metadata.begin()+32,metadata.begin()+288,0xef);
    prefixed.file.insert(prefixed.file.begin(),metadata);
    assert(!inspect(read,&prefixed,prefixed.file.size()*512,plan,crcs.data(),crcs.size(),inspected));
    assert(prefixed.inspection.size()==prefixed.file.size()+1 && prefixed.inspection.back()[0]==prefixed.file.size());
    assert(plan.file_first_block==1&&plan.blocks==17&&plan.erase_bytes==8192);
    auto bad_metadata=prefixed;bad_metadata.file[0][40]=0;reject(bad_metadata);
    auto bad_layout=candidate();word(bad_layout.file[2],72,1);reject(bad_layout);
    reject(candidate(),17*512-1);auto failing=candidate();failing.fail_read=4;reject(failing);
    auto cancelled=candidate();cancelled.cancel_after=8;reject(cancelled); // progress callback can cancel before the next read
    auto last_read_failure=candidate();last_read_failure.fail_read=16;reject(last_read_failure);
    auto other=candidate();other.file[1][260]^=1;reject(other);
    auto map=candidate();assert(!inspect(read,&map,map.file.size()*512,plan,crcs.data(),crcs.size()));
    map.file[0][100]^=1;assert(write(plan,crcs.data(),work,writer(map))==WriteResult::ChangedFile&&map.erased.empty());
    for(int kind=0;kind<4;++kind) {
        auto b=candidate();assert(!inspect(read,&b,b.file.size()*512,plan,crcs.data(),crcs.size()));
        b.fail_read=kind==0?16:-1;b.fail_erase=kind==1;b.fail_program=kind==2;b.fail_verify=kind==3;
        assert(write(plan,crcs.data(),work,writer(b))==static_cast<WriteResult>(kind==0?1:kind+2));
        assert(b.progress.back()[1]<plan.erase_bytes); // Never report verified 100% on a failure.
    }
    auto without_display=candidate();assert(!inspect(read,&without_display,without_display.file.size()*512,plan,crcs.data(),crcs.size()));
    auto silent=writer(without_display);silent.progress=nullptr;
    assert(write(plan,crcs.data(),work,silent)==WriteResult::Success && without_display.progress.empty());
    auto lcd_failure=candidate();assert(!inspect(read,&lcd_failure,lcd_failure.file.size()*512,plan,crcs.data(),crcs.size()));
    rmb::update_progress::initialize(absent,&disconnected,Panel::send);lcd_failure.display=&absent;
    assert(write(plan,crcs.data(),work,writer(lcd_failure))==WriteResult::Success && !absent.enabled);
    if(argc==2) {
        FILE* f=std::fopen(argv[1],"rb");assert(f);std::fseek(f,0,SEEK_END);auto bytes=std::ftell(f);
        const char* error=inspect([](void* p,std::uint32_t index,std::uint8_t out[512]) {
            auto* file=static_cast<FILE*>(p);return !std::fseek(file,long(index)*512,SEEK_SET)&&std::fread(out,1,512,file)==512;
        },f,bytes,plan,crcs.data(),crcs.size());std::fclose(f);
        if(error)std::fprintf(stderr,"Actual UF2 rejected: %s\n",error);
        assert(!error);
        std::printf("Actual UF2: %u blocks, version=%s build=%s\n",plan.blocks,plan.version,plan.build);
    }
    std::puts("UF2 validation / bounded sector writer PASS");
}
