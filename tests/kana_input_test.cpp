#include "kana_input.hpp"
#include <cassert>
#include <cstring>
#include <string>

using rmb::kana_input::Composition;
using rmb::kana_input::Mode;

static void type(Composition& composition,const char* roman) {
    for(const char* at=roman;*at;++at) assert(composition.append_ascii(*at));
}

int main() {
    assert(rmb::kana_input::mode_from_setting(nullptr)==Mode::English);
    assert(rmb::kana_input::mode_from_setting("unknown")==Mode::English);
    assert(rmb::kana_input::mode_from_setting("HIRAGANA")==Mode::Hiragana);
    assert(rmb::kana_input::mode_from_setting("KaTaKaNa")==Mode::Katakana);
    const struct { const char* roman;const char* kana; } cases[] = {
        {"nihongo","にほんご"},{"konnichiha","こんにちは"},{"gakkou","がっこう"},
        {"kya","きゃ"},{"kyu","きゅ"},{"kyo","きょ"},{"sha","しゃ"},{"sya","しゃ"},
        {"shi","し"},{"si","し"},{"chi","ち"},{"ti","ち"},{"tsu","つ"},{"tu","つ"},
        {"kan'i","かんい"},{"n","ん"},{"nn","ん"},{"nna","んな"},{"nnya","んにゃ"},
        {"nya","にゃ"},{"nny","んny"},{"nnn","んん"},{"nka","んか"},{"na","な"},
        {"ltu","っ"},{"xtu","っ"},{"ltsu","っ"},{"xtsu","っ"},
        {"ga za da ba pa","が ざ だ ば ぱ"},{"xalixyulyo","ぁぃゅょ"},
        {"Q42!?","Q42!?"},{"qq","qq"},{"A","あ"},{"k","k"},{"N'","ん"}
    };
    Composition composition;
    assert(!composition.pending() && composition.mode()==Mode::English);
    assert(!composition.append_ascii('a'));
    composition.set_mode(Mode::Hiragana);
    for(const auto& example:cases) {
        composition.clear();type(composition,example.roman);
        assert(std::strcmp(composition.finalized(),example.kana)==0);
        assert(composition.finalized_size()==std::strlen(example.kana));
        assert(rmb::utf8::valid(composition.finalized(),composition.finalized_size()));
        assert(composition.pending()); // Finalizing is a read, not a commit.
    }
    composition.clear();type(composition,"nihongo");
    const auto original=std::string(composition.preview());
    composition.set_mode(Mode::Katakana);
    assert(std::strcmp(composition.preview(),"ニホンゴ")==0);
    composition.set_mode(Mode::Hiragana);
    assert(std::strcmp(composition.preview(),original.c_str())==0);
    composition.clear();type(composition,"n");
    assert(std::strcmp(composition.preview(),"n")==0);
    assert(std::strcmp(composition.finalized(),"ん")==0);
    assert(std::strcmp(composition.preview(),"n")==0);
    type(composition,"n");assert(std::strcmp(composition.preview(),"ん")==0);
    assert(composition.backspace() && !composition.pending());
    composition.clear();type(composition,"ky");
    assert(composition.backspace() && std::strcmp(composition.preview(),"k")==0);
    type(composition,"ya");assert(std::strcmp(composition.preview(),"きゃ")==0);
    assert(composition.backspace() && std::strcmp(composition.preview(),"き")==0);
    type(composition,"u");assert(std::strcmp(composition.preview(),"きう")==0);
    assert(composition.backspace() && composition.backspace() && !composition.pending());
    assert(!composition.backspace());
    composition.clear();
    for(std::size_t i=0;i<Composition::kMaxBytes/3;++i) assert(composition.append_ascii('a'));
    assert(composition.size()==Composition::kMaxBytes);
    const auto full=std::string(composition.preview());
    assert(!composition.append_ascii('i') && !composition.append_ascii('n'));
    assert(std::string(composition.preview())==full);
    assert(composition.backspace() && composition.append_ascii('n'));
    assert(composition.finalized_size()==Composition::kMaxBytes);
    assert(composition.append_ascii('n'));
    assert(composition.finalized_size()==Composition::kMaxBytes);
    const auto full_nn=std::string(composition.finalized());
    assert(!composition.append_ascii('i'));
    assert(std::string(composition.finalized())==full_nn);
    composition.clear();assert(!composition.pending() && composition.size()==0);
    assert(!composition.append_ascii('\n'));
}
