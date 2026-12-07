#pragma once
#include <cstdint>
#include <cstring>
#include "utf8.hpp"
namespace rmb {
// Pixel viewport excludes existing 6x8 status/footer overlays. Console cursor
// rows are relative to the viewport, so every runtime row is a full 16 pixels.
struct Text16Console {
    static constexpr int columns=40,max_rows=20;
    static constexpr std::uint32_t continuation=0xffffffff;
    std::uint32_t shadow[max_rows][columns]{};
    std::uint32_t row_fg[max_rows]{}, row_bg[max_rows]{};
    bool row_style[max_rows]{};
    int column=0,row=0,top=24,rows=18;
    using Draw=void (*)(int,int,std::uint32_t,int);
    using Clear=void (*)(int,int);
    using Move=bool (*)(int,int,int);
    using Repaint=void (*)();
    Draw draw=nullptr;Clear erase=nullptr;Move move=nullptr;Repaint repaint=nullptr;
    void clear() {
        for(auto& line:shadow)for(auto& cp:line)cp=' ';
        column=row=0;
        for(auto& valid:row_style) valid=false;
        if(erase)erase(top,top+rows*16-1);
    }
    void redraw() const {
        if(repaint){repaint();return;}
        if(!draw)return;
        for(int y=0;y<rows;++y)for(int x=0;x<columns;++x)
            if(shadow[y][x]!=continuation)draw(x*8,top+y*16,shadow[y][x],utf8::columns(shadow[y][x]));
    }
    void scroll(int count) {
        if(count<=0)return;
        if(count>=rows){clear();return;}
        const bool moved=move && move(top,rows,count);
        std::memmove(shadow,shadow[count],std::size_t(rows-count)*sizeof(shadow[0]));
        std::memmove(row_fg,row_fg+count,std::size_t(rows-count)*sizeof(row_fg[0]));
        std::memmove(row_bg,row_bg+count,std::size_t(rows-count)*sizeof(row_bg[0]));
        std::memmove(row_style,row_style+count,std::size_t(rows-count)*sizeof(row_style[0]));
        for(int y=rows-count;y<rows;++y) {
            for(auto& cp:shadow[y])cp=' ';
            row_style[y]=false;
        }
        row=row>=count?row-count:0;
        if(moved) { if(erase)erase(top+(rows-count)*16,top+rows*16-1); }
        else redraw();
    }
    void newline(){column=0;if(++row>=rows){scroll(1);row=rows-1;}}
    void locate(int x,int y) {
        column=x<0?0:x>=columns?columns-1:x;
        row=y<0?0:y>=rows?rows-1:y;
        if(shadow[row][column]==continuation&&column)--column;
    }
    void clear_cell(int x) {
        if(x<0||x>=columns)return;
        if(shadow[row][x]==continuation&&x)--x;
        const auto wide=utf8::columns(shadow[row][x]);
        for(int i=0;i<wide&&x+i<columns;++i){shadow[row][x+i]=' ';if(draw)draw((x+i)*8,top+row*16,' ',1);}
    }
    void clear_to_eol() {
        auto start=column;if(start<columns&&shadow[row][start]==continuation)--start;
        for(int x=start;x<columns;++x){shadow[row][x]=' ';if(draw)draw(x*8,top+row*16,' ',1);}
    }
    void put(std::uint32_t cp) {
        if(cp=='\r'){column=0;return;}
        if(cp=='\n'){newline();return;}
        if(cp=='\b'||cp==127){if(column){--column;if(shadow[row][column]==continuation&&column)--column;clear_cell(column);}return;}
        if(cp<32)return;
        const auto width=utf8::columns(cp);
        if(column+width>columns)newline();
        row_style[row]=false;
        clear_cell(column);if(width==2)clear_cell(column+1);
        shadow[row][column]=cp;if(width==2)shadow[row][column+1]=continuation;
        if(draw)draw(column*8,top+row*16,cp,width);
        column+=width;
    }
};
// A provider returns 16 scanlines, high bit at the left, and the requested
// width in halfwidth cells. Missing glyphs use the built-in placeholder.
using Text16GlyphProvider=bool (*)(std::uint32_t,std::uint16_t[16],int);
}
