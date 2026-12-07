from pathlib import Path
import hashlib
import contextlib
import io
import sys
import struct
import zlib
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import build_cpd as cpd

def main():
    with contextlib.redirect_stdout(io.StringIO()):
        cpd.standard(True)
        cpd.large(True)
    source = """;; okuri-ari entries.
おくr /送/
たb /食;food/食/喰/
たべr /食べ/
よm /読/詠/
かk /書/描/
しr /知/
ぃx /小/
へんしょう /貶称/
よM /大文字/
あーr /長音/
;; okuri-nasi entries.
にほんご /日本語;language/日本語/ニホンゴ/
かんじ /漢字/幹事/
すう# /数#/
きごう /#0/記号/
しき /(concat \"a/b\")/
ぐるーぷ /[い/居/]/
あの /候補;annotation/
ちゅうしゃく /候補;parentheses (notes) and [brackets]/
えすけーぷ /前/逃\\/げ/後/
しきふくすう /安全/(concat "a/b")/後/
すうち /#0/数#3/数/
ふせい /正常/制御\u0001/\u007f/
から //
こわれ /終端なし
""".encode("utf-8")
    data,stats=cpd.convert(source,"utf-8")
    assert cpd.convert(source,"utf-8")[0]==data
    entries=cpd.inspect(data)
    assert entries["にほんご"]==["日本語","ニホンゴ"]
    assert entries["かんじ"]==["漢字","幹事"] and entries["あの"]==["候補"]
    assert entries["おくr"]==["送"] and entries["たb"]==["食","喰"]
    assert entries["たべr"]==["食べ"] and entries["かk"]==["書","描"]
    assert entries["よm"]==["読","詠"] and entries["ぃx"]==["小"]
    assert entries["あーr"]==["長音"]
    assert "へんしょう" not in entries and "よM" not in entries
    assert entries["ちゅうしゃく"]==["候補"] and entries["すうち"]==["数"] and entries["ふせい"]==["正常"]
    assert "すう#" not in entries and "しき" not in entries and "ぐるーぷ" not in entries
    assert "しきふくすう" not in entries and "えすけーぷ" not in entries and "から" not in entries
    assert stats["output_okuri_ari_readings"]==8 and stats["invalid_okuri_ari_readings_excluded"]==2
    assert stats["duplicate_candidates_removed"]==2 and stats["annotations_removed"]==4
    assert stats["unsupported_expression_entries_excluded"]==2 and stats["unsupported_escape_entries_excluded"]==1
    assert stats["unsupported_okuri_block_entries_excluded"]==1 and stats["numeric_readings_excluded"]==1
    assert stats["numeric_candidates_excluded"]==3 and stats["special_candidates_excluded"]==3
    assert stats["empty_entries_excluded"]==1 and stats["malformed_entries"]==1
    for position in (0,8,10,12,16,20,24,28,32,36,40,44,48,52,54,56,64,len(data)-1):
        bad=bytearray(data);bad[position]^=255
        try:cpd.inspect(bad)
        except (ValueError,UnicodeError,struct.error):pass
        else:raise AssertionError(position)
    def invalid(mutator):
        bad=bytearray(data)
        mutator(bad)
        # Keep CRC valid so semantic validation, rather than checksum alone,
        # rejects forged counts/offsets/UTF-8 and truncated candidate tables.
        bad[48:52]=b"\0"*4
        struct.pack_into("<I",bad,48,zlib.crc32(bad))
        try:cpd.inspect(bad)
        except (ValueError,UnicodeError,struct.error):return
        raise AssertionError("accepted malformed CPD with recomputed CRC")
    invalid(lambda b:struct.pack_into("<I",b,16,0xffffffff))
    invalid(lambda b:struct.pack_into("<I",b,20,0xffffffff))
    invalid(lambda b:struct.pack_into("<I",b,64,0xffffffff))
    invalid(lambda b:struct.pack_into("<H",b,68,cpd.MAX_READING+1))
    invalid(lambda b:struct.pack_into("<H",b,70,65535))
    invalid(lambda b:struct.pack_into("<I",b,72,0xffffffff))
    invalid(lambda b:struct.pack_into("<I",b,76,0xffffffff))
    invalid(lambda b:struct.pack_into("<I",b,80,1))
    key_region=struct.unpack_from("<I",data,28)[0]
    value_region=struct.unpack_from("<I",data,36)[0]
    invalid(lambda b:b.__setitem__(key_region,0xff))
    invalid(lambda b:struct.pack_into("<I",b,value_region,0xffffffff))
    first_payload=value_region+struct.unpack_from("<I",data,value_region)[0]
    invalid(lambda b:b.__setitem__(first_payload,0xff))
    # Conversion of larger dictionaries still produces a sorted fixed-record
    # index and direct candidate offsets; no engine is embedded in firmware.
    words=[chr(0x3041+a//80)+chr(0x3041+a%80) for a in range(6000)]
    large=(";; okuri-nasi entries.\n"+"\n".join(w+" /漢字/" for w in words)).encode()
    converted,_=cpd.convert(large,"utf-8");assert len(cpd.inspect(converted))==6000
    # Candidate/key bounds include exact byte edge and one byte over. Reject an
    # entire oversize UTF-8 string rather than slicing through a codepoint.
    key="あ"*(cpd.MAX_READING//3)
    bounded=(";; okuri-nasi entries.\n"+key+" /"+"漢"*64+"/"+"漢"*64+"A/\n"+key+"あ /超過/\n").encode()
    bounded_data,bounded_stats=cpd.convert(bounded,"utf-8")
    assert cpd.inspect(bounded_data)[key]==["漢"*64]
    assert bounded_stats["long_readings_excluded"]==1 and bounded_stats["long_candidates_excluded"]==1
    for kind, settings in cpd.SOURCES.items():
        raw=(cpd.ROOT/f"third_party/skk/SKK-JISYO.{kind}").read_bytes()
        assert hashlib.sha1(b"blob "+str(len(raw)).encode()+b"\0"+raw).hexdigest()==settings["blob"]
        first,first_stats=cpd.convert(raw)
        second,second_stats=cpd.convert(raw)
        assert first==second and first_stats==second_stats
        original=cpd.inspect(first)
        assert "日本語" in original["にほんご"] and "食" in original["たb"]
        assert "書" in original["かk"] and "読" in original["よm"]
        assert first_stats["output_okuri_ari_readings"]>1000
        assert first_stats["output_okuri_nasi_readings"]>6000
        assert first==(cpd.ROOT/settings["directory"]/f"CPB/DICT/SKK_{kind}.CPD").read_bytes()
        if kind=="M":
            assert (first_stats["output_okuri_nasi_readings"], first_stats["output_okuri_nasi_candidates"])==(6474,10332)
        else:
            assert len(original)==147492 and original["たべr"]==["食べ"]
    print("CPD actual fixed M/L repeated byte identity / okuri keys / safe exclusions / UTF-8 bounds / malformed data PASS")

if __name__=="__main__":main()
