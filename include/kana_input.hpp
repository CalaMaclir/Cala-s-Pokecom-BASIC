#pragma once

#include "utf8.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rmb::kana_input {

enum class Mode : std::uint8_t { English, Hiragana, Katakana, KanaKanji };
constexpr bool is_kana(Mode mode) { return mode != Mode::English; }
constexpr Mode toggle_kana_mode(Mode mode) {
    return is_kana(mode) ? Mode::English : Mode::KanaKanji;
}
constexpr const char* mode_name(Mode mode) {
    return mode == Mode::KanaKanji ? "Kana Kanji" : mode == Mode::Hiragana ? "Hiragana" :
           mode == Mode::Katakana ? "Katakana" : "English";
}
inline Mode mode_from_setting(const char* text) {
    auto equals = [&](const char* expected) {
        if(!text) return false;
        std::size_t at=0;
        while(text[at] && expected[at]) {
            const char c=text[at]>='A' && text[at]<='Z' ? char(text[at]+'a'-'A') : text[at];
            if(c!=expected[at]) return false;
            ++at;
        }
        return text[at]==expected[at];
    };
    if (equals("kana-kanji")) return Mode::KanaKanji;
    if (equals("hiragana")) return Mode::Hiragana;
    if (equals("katakana")) return Mode::Katakana;
    return Mode::English;
}
constexpr const char* mode_setting(Mode mode) {
    return mode == Mode::KanaKanji ? "kana-kanji" : mode == Mode::Hiragana ? "hiragana" : mode == Mode::Katakana ? "katakana" : "english";
}

enum class Form : std::uint8_t { Hiragana, Katakana, HalfKatakana, FullAlpha, HalfAlpha };

// No dictionary, allocation or I/O. Callers own event dispatch and atomic insertion.
// Converted text stays in Hiragana internally; switching script changes only rendering.
// Unmatched ASCII survives unchanged. A commit does not mutate composition; clear only
// after the caller's complete insertion succeeds.
class Composition {
public:
    static constexpr std::size_t kMaxBytes = 384;
    static constexpr std::size_t kRomanBytes = 8;
    static constexpr std::size_t kSourceBytes = 384;
    static constexpr std::size_t kDisplayBytes = kSourceBytes * 3;

    Mode mode() const { return mode_; }
    void set_mode(Mode mode) { mode_ = mode; form_ = mode==Mode::Katakana ? Form::Katakana : Form::Hiragana; explicit_form_=false; }
    // A hotkey changes future typing, leaving the retained reading and its
    // temporary F1-F5 form intact until commit or cancellation.
    void switch_mode(Mode mode) { if(pending()) mode_=mode; else set_mode(mode); }
    void set_form(Form form) { form_=form; explicit_form_=true; }
    Form form() const { return form_; }
    const char* original() const { return original_; }
    std::size_t original_size() const { return original_size_; }
    const char* reading() const { render(true,Form::Hiragana); return rendered_; }
    bool pending() const { return converted_size_ != 0 || roman_size_ != 0; }
    void clear() { converted_size_ = roman_size_ = original_size_ = 0; converted_[0] = roman_[0] = original_[0] = '\0'; form_=mode_==Mode::Katakana ? Form::Katakana : Form::Hiragana; explicit_form_=false; }
    const char* preview() const { render(false,form_); return rendered_; }
    std::size_t size() const { render(false,form_); return rendered_size_; }
    const char* finalized() const { render(true,form_); return rendered_; }
    std::size_t finalized_size() const { render(true,form_); return rendered_size_; }

    bool append_ascii(char c) {
        if (c < 32 || c > 126 || !is_kana(mode_) || original_size_==kSourceBytes) return false;
        // Normalize a prospective small roman suffix, then apply as one transaction.
        char next[kRomanBytes + 2] = {};
        std::memcpy(next, roman_, roman_size_);
        next[roman_size_] = c;
        std::size_t count = roman_size_ + 1;
        char emitted[40] = {};
        std::size_t emitted_size = 0;
        std::uint16_t emitted_ends[40] = {};
        std::size_t consumed=0;
        auto emit = [&](const char* text, std::size_t roman_bytes) {
            const auto bytes = std::strlen(text);
            if (emitted_size + bytes >= sizeof(emitted)) return false;
            const auto points=utf8::count(text,bytes);
            std::size_t point=0;
            for(std::size_t at=0;at<bytes;) {
                const auto end=utf8::next(text,bytes,at); ++point;
                const auto source_end=original_size_-roman_size_+consumed+(point*roman_bytes+points-1)/points;
                for(auto i=at;i<end;++i) emitted_ends[emitted_size+i]=static_cast<std::uint16_t>(source_end);
                at=end;
            }
            std::memcpy(emitted + emitted_size, text, bytes);
            emitted_size += bytes;
            return true;
        };
        auto remove = [&](std::size_t bytes) {
            std::memmove(next, next + bytes, count - bytes);
            count -= bytes; consumed+=bytes; next[count] = '\0';
        };
        while (count != 0) {
            const char first = lower(next[0]);
            const char second = count > 1 ? lower(next[1]) : '\0';
            if (first == 'n') {
                if (count == 1 || (count == 2 && second == 'n')) break;
                if (second == '\'') { if (!emit("ん",2)) return false; remove(2); continue; }
                if (second == 'n') {
                    const char third = lower(next[2]);
                    const auto used=vowel(third) || third=='y' ? 1u : 2u;
                    if (!emit("ん",used)) return false;
                    remove(used);
                    continue;
                }
                if (!vowel(second) && second != 'y') {
                    if (!emit("ん",1)) return false;
                    remove(1); continue;
                }
            }
            if (count >= 2 && first == second && can_double(first)) {
                if (!emit("っ",1)) return false;
                remove(1); continue;
            }
            const Entry* exact = nullptr;
            bool prefix = false;
            for (const auto& entry : table_) {
                std::size_t i = 0;
                while (i < count && entry.roman[i] && lower(next[i]) == entry.roman[i]) ++i;
                if (i == count) {
                    if (!entry.roman[i]) exact = &entry;
                    else prefix = true;
                }
            }
            if (exact) { if (!emit(exact->kana,count)) return false; remove(count); continue; }
            if (prefix) break;
            char unchanged[2] = {next[0], '\0'};
            if (!emit(unchanged,1)) return false;
            remove(1);
        }
        // Reserving the final n/nn rendering ensures finalization always fits.
        const auto roman_extent = count && lower(next[0]) == 'n' &&
            (count == 1 || (count == 2 && lower(next[1]) == 'n')) ? 3u : count;
        if (count > kRomanBytes || converted_size_ + emitted_size + roman_extent > kMaxBytes) return false;
        std::memcpy(origin_ends_+converted_size_,emitted_ends,emitted_size*sizeof(std::uint16_t));
        original_[original_size_++]=c; original_[original_size_]=0;
        std::memcpy(converted_ + converted_size_, emitted, emitted_size);
        converted_size_ += emitted_size; converted_[converted_size_] = '\0';
        std::memcpy(roman_, next, count + 1); roman_size_ = count;
        return true;
    }

    bool backspace() {
        if (roman_size_) {
            const auto removed=roman_size_ == 2 && lower(roman_[0]) == 'n' && lower(roman_[1]) == 'n' ? 2u : 1u;
            roman_size_-=removed; original_size_-=removed; original_[original_size_]=0;
            roman_[roman_size_] = '\0'; return true;
        }
        if (!converted_size_) return false;
        converted_size_ = utf8::previous(converted_, converted_size_, converted_size_);
        converted_[converted_size_] = '\0'; original_size_=converted_size_ ? origin_ends_[converted_size_-1] : 0; original_[original_size_]=0; return true;
    }

private:
    struct Entry { const char* roman; const char* kana; };
    static char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c; }
    static bool vowel(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }
    static bool can_double(char c) { return c && std::strchr("bcdfghjkmprstvz", c) != nullptr; }
    static std::size_t encode_form(std::uint32_t cp,Form form,char* out) {
        if(cp>=0x3041 && cp<=0x3096 && (form==Form::Katakana || form==Form::HalfKatakana)) cp+=0x60;
        if(form==Form::HalfKatakana) {
            for(const auto& entry:half_) if(cp==entry.wide) {
                auto n=utf8::encode(entry.first,out);
                if(entry.second) n+=utf8::encode(entry.second,out+n);
                return n;
            }
        }
        if(form==Form::FullAlpha && cp>=0x21 && cp<=0x7e) cp+=0xfee0;
        if(form==Form::FullAlpha && cp==' ') cp=0x3000;
        return utf8::encode(cp,out);
    }
    void render(bool final,Form form) const {
        rendered_size_=0;
        if(form==Form::FullAlpha || form==Form::HalfAlpha) {
            for(std::size_t at=0;at<original_size_;++at)
                rendered_size_+=encode_form(static_cast<unsigned char>(original_[at]),form,rendered_+rendered_size_);
        } else {
            for(std::size_t at=0;at<converted_size_;) {
                const auto character=utf8::decode(converted_+at,converted_size_-at);
                rendered_size_+=encode_form(character.codepoint,form,rendered_+rendered_size_);
                at+=character.bytes;
            }
            const bool terminal_n=roman_size_ && lower(roman_[0])=='n' &&
                (roman_size_==1 || (roman_size_==2 && lower(roman_[1])=='n'));
            if(terminal_n && (final || explicit_form_ || roman_size_==2))
                rendered_size_+=encode_form(0x3093,form,rendered_+rendered_size_);
            else { std::memcpy(rendered_+rendered_size_,roman_,roman_size_); rendered_size_+=roman_size_; }
        }
        rendered_[rendered_size_]=0;
    }
    struct Half { std::uint32_t wide; std::uint16_t first,second; };
    inline static constexpr Half half_[]={
        {0x3001,0xff64,0x0000},
        {0x3002,0xff61,0x0000},
        {0x300c,0xff62,0x0000},
        {0x300d,0xff63,0x0000},
        {0x3099,0xff9e,0x0000},
        {0x309a,0xff9f,0x0000},
        {0x30a1,0xff67,0x0000},
        {0x30a2,0xff71,0x0000},
        {0x30a3,0xff68,0x0000},
        {0x30a4,0xff72,0x0000},
        {0x30a5,0xff69,0x0000},
        {0x30a6,0xff73,0x0000},
        {0x30a7,0xff6a,0x0000},
        {0x30a8,0xff74,0x0000},
        {0x30a9,0xff6b,0x0000},
        {0x30aa,0xff75,0x0000},
        {0x30ab,0xff76,0x0000},
        {0x30ac,0xff76,0xff9e},
        {0x30ad,0xff77,0x0000},
        {0x30ae,0xff77,0xff9e},
        {0x30af,0xff78,0x0000},
        {0x30b0,0xff78,0xff9e},
        {0x30b1,0xff79,0x0000},
        {0x30b2,0xff79,0xff9e},
        {0x30b3,0xff7a,0x0000},
        {0x30b4,0xff7a,0xff9e},
        {0x30b5,0xff7b,0x0000},
        {0x30b6,0xff7b,0xff9e},
        {0x30b7,0xff7c,0x0000},
        {0x30b8,0xff7c,0xff9e},
        {0x30b9,0xff7d,0x0000},
        {0x30ba,0xff7d,0xff9e},
        {0x30bb,0xff7e,0x0000},
        {0x30bc,0xff7e,0xff9e},
        {0x30bd,0xff7f,0x0000},
        {0x30be,0xff7f,0xff9e},
        {0x30bf,0xff80,0x0000},
        {0x30c0,0xff80,0xff9e},
        {0x30c1,0xff81,0x0000},
        {0x30c2,0xff81,0xff9e},
        {0x30c3,0xff6f,0x0000},
        {0x30c4,0xff82,0x0000},
        {0x30c5,0xff82,0xff9e},
        {0x30c6,0xff83,0x0000},
        {0x30c7,0xff83,0xff9e},
        {0x30c8,0xff84,0x0000},
        {0x30c9,0xff84,0xff9e},
        {0x30ca,0xff85,0x0000},
        {0x30cb,0xff86,0x0000},
        {0x30cc,0xff87,0x0000},
        {0x30cd,0xff88,0x0000},
        {0x30ce,0xff89,0x0000},
        {0x30cf,0xff8a,0x0000},
        {0x30d0,0xff8a,0xff9e},
        {0x30d1,0xff8a,0xff9f},
        {0x30d2,0xff8b,0x0000},
        {0x30d3,0xff8b,0xff9e},
        {0x30d4,0xff8b,0xff9f},
        {0x30d5,0xff8c,0x0000},
        {0x30d6,0xff8c,0xff9e},
        {0x30d7,0xff8c,0xff9f},
        {0x30d8,0xff8d,0x0000},
        {0x30d9,0xff8d,0xff9e},
        {0x30da,0xff8d,0xff9f},
        {0x30db,0xff8e,0x0000},
        {0x30dc,0xff8e,0xff9e},
        {0x30dd,0xff8e,0xff9f},
        {0x30de,0xff8f,0x0000},
        {0x30df,0xff90,0x0000},
        {0x30e0,0xff91,0x0000},
        {0x30e1,0xff92,0x0000},
        {0x30e2,0xff93,0x0000},
        {0x30e3,0xff6c,0x0000},
        {0x30e4,0xff94,0x0000},
        {0x30e5,0xff6d,0x0000},
        {0x30e6,0xff95,0x0000},
        {0x30e7,0xff6e,0x0000},
        {0x30e8,0xff96,0x0000},
        {0x30e9,0xff97,0x0000},
        {0x30ea,0xff98,0x0000},
        {0x30eb,0xff99,0x0000},
        {0x30ec,0xff9a,0x0000},
        {0x30ed,0xff9b,0x0000},
        {0x30ef,0xff9c,0x0000},
        {0x30f2,0xff66,0x0000},
        {0x30f3,0xff9d,0x0000},
        {0x30f4,0xff73,0xff9e},
        {0x30f7,0xff9c,0xff9e},
        {0x30fa,0xff66,0xff9e},
        {0x30fb,0xff65,0x0000},
        {0x30fc,0xff70,0x0000},
    };

    inline static constexpr Entry table_[] = {
        {"a","あ"},{"i","い"},{"u","う"},{"e","え"},{"o","お"},
        {"ka","か"},{"ki","き"},{"ku","く"},{"ke","け"},{"ko","こ"},
        {"sa","さ"},{"si","し"},{"shi","し"},{"su","す"},{"se","せ"},{"so","そ"},
        {"ta","た"},{"ti","ち"},{"chi","ち"},{"tu","つ"},{"tsu","つ"},{"te","て"},{"to","と"},
        {"na","な"},{"ni","に"},{"nu","ぬ"},{"ne","ね"},{"no","の"},
        {"ha","は"},{"hi","ひ"},{"hu","ふ"},{"fu","ふ"},{"he","へ"},{"ho","ほ"},
        {"ma","ま"},{"mi","み"},{"mu","む"},{"me","め"},{"mo","も"},
        {"ya","や"},{"yu","ゆ"},{"yo","よ"},
        {"ra","ら"},{"ri","り"},{"ru","る"},{"re","れ"},{"ro","ろ"},
        {"wa","わ"},{"wo","を"},{"wi","うぃ"},{"we","うぇ"},
        {"ga","が"},{"gi","ぎ"},{"gu","ぐ"},{"ge","げ"},{"go","ご"},
        {"za","ざ"},{"zi","じ"},{"ji","じ"},{"zu","ず"},{"ze","ぜ"},{"zo","ぞ"},
        {"da","だ"},{"di","ぢ"},{"du","づ"},{"de","で"},{"do","ど"},
        {"ba","ば"},{"bi","び"},{"bu","ぶ"},{"be","べ"},{"bo","ぼ"},
        {"pa","ぱ"},{"pi","ぴ"},{"pu","ぷ"},{"pe","ぺ"},{"po","ぽ"},
        {"kya","きゃ"},{"kyu","きゅ"},{"kyo","きょ"},
        {"gya","ぎゃ"},{"gyu","ぎゅ"},{"gyo","ぎょ"},
        {"sya","しゃ"},{"syu","しゅ"},{"syo","しょ"},{"sha","しゃ"},{"shu","しゅ"},{"sho","しょ"},
        {"tya","ちゃ"},{"tyu","ちゅ"},{"tyo","ちょ"},{"cha","ちゃ"},{"chu","ちゅ"},{"cho","ちょ"},
        {"cya","ちゃ"},{"cyu","ちゅ"},{"cyo","ちょ"},
        {"nya","にゃ"},{"nyu","にゅ"},{"nyo","にょ"},
        {"hya","ひゃ"},{"hyu","ひゅ"},{"hyo","ひょ"},
        {"mya","みゃ"},{"myu","みゅ"},{"myo","みょ"},
        {"rya","りゃ"},{"ryu","りゅ"},{"ryo","りょ"},
        {"bya","びゃ"},{"byu","びゅ"},{"byo","びょ"},
        {"pya","ぴゃ"},{"pyu","ぴゅ"},{"pyo","ぴょ"},
        {"jya","じゃ"},{"jyu","じゅ"},{"jyo","じょ"},{"ja","じゃ"},{"ju","じゅ"},{"jo","じょ"},
        {"zya","じゃ"},{"zyu","じゅ"},{"zyo","じょ"},{"dya","ぢゃ"},{"dyu","ぢゅ"},{"dyo","ぢょ"},
        {"xa","ぁ"},{"xi","ぃ"},{"xu","ぅ"},{"xe","ぇ"},{"xo","ぉ"},
        {"la","ぁ"},{"li","ぃ"},{"lu","ぅ"},{"le","ぇ"},{"lo","ぉ"},
        {"xya","ゃ"},{"xyu","ゅ"},{"xyo","ょ"},{"lya","ゃ"},{"lyu","ゅ"},{"lyo","ょ"},
        {"xtu","っ"},{"xtsu","っ"},{"ltu","っ"},{"ltsu","っ"},{"xwa","ゎ"},{"lwa","ゎ"},
        {"xka","ゕ"},{"xke","ゖ"},{"lka","ゕ"},{"lke","ゖ"},
        {"fa","ふぁ"},{"fi","ふぃ"},{"fe","ふぇ"},{"fo","ふぉ"},
        {"va","ゔぁ"},{"vi","ゔぃ"},{"vu","ゔ"},{"ve","ゔぇ"},{"vo","ゔぉ"},
        {"she","しぇ"},{"je","じぇ"},{"che","ちぇ"},{"tsa","つぁ"},{"tsi","つぃ"},{"tse","つぇ"},{"tso","つぉ"}
    };

    Mode mode_ = Mode::English;
    std::size_t converted_size_ = 0, roman_size_ = 0;
    char converted_[kMaxBytes + 1] = {};
    char roman_[kRomanBytes + 1] = {};
    char original_[kSourceBytes+1] = {};
    std::uint16_t origin_ends_[kMaxBytes] = {};
    std::size_t original_size_=0;
    Form form_=Form::Hiragana;
    bool explicit_form_=false;
    mutable char rendered_[kDisplayBytes + 1] = {};
    mutable std::size_t rendered_size_ = 0;
};

} // namespace rmb::kana_input
