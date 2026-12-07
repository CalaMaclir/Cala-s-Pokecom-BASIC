REM Overwrites DEMOLOG.CSV in the SD root when CLOSE succeeds.
REM Run while BASIC owns the SD card (USB MSC disconnected).
OPEN "DEMOLOG.CSV" FOR OUTPUT AS #1
FOR I%=1% TO 10%
PRINT #1,I%,CDBL(I%)/3#,"sample, quoted"
NEXT I%
CLOSE #1
OPEN "DEMOLOG.CSV" FOR INPUT AS #1
WHILE NOT EOF(1)
INPUT #1,I%,VALUE#,LABEL$
PRINT I%;": ";VALUE#;" ";LABEL$
WEND
CLOSE #1
END
