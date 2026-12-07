REM Integer uses signed 32-bit storage without float conversion.
I%=16777217%
PRINT "Exact integer: ";I%
PRINT "Minimum: ";-2147483648%
PRINT "Maximum: ";2147483647%
FOR N%=1% TO 5%
PRINT N%;" squared = ";N%*N%
NEXT N%
END
