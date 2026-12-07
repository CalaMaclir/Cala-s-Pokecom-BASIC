REM Display formatting leaves the stored value unchanged.
PRICE#=1234.567#
PRINT USING "#,##0.00";PRICE#
PRINT FORMAT$(PRICE#,"000000.00")
PRINT FORMAT$(-12.5#,"+0.00")
PRINT "Stored value: ";PRICE#
END
