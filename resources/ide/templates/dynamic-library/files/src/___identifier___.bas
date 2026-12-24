' ___name___

#include Once "___identifier___.bi"

Extern "C"
    ' Programs can only use what has Export.
    Function ___identifier___Add(ByVal a As Long, ByVal b As Long) As Long Export
        Return a + b
    End Function
End Extern
