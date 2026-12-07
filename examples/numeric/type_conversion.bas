REM CSNG rounds to Single; CDBL preserves this Integer exactly.
I%=16777217%
A=CSNG(I%)
D#=CDBL(I%)
PRINT "Integer: ";I%
PRINT "Single: ";A
PRINT "Double: ";D#
PRINT "CINT truncates: ";CINT(-1.9#)
PRINT "INT floors: ";INT(-1.9#)
END
