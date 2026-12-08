/* The kinds of the IR's records, written by irw and read by irr; README, "Two
   passes", is the account, and tools/irdump.py prints a file of them.  2 and 3,
   once a type's and an identifier's own records, are no longer written: the
   numbers after them stay as they are. */
const int IR_LINE = 1, IR_TYPE = 2, IR_ID = 3, IR_END = 4,
    IR_SETUP = 5, IR_MODULE = 6, IR_DECLS = 7, IR_FLUSH = 8, IR_STRING = 9,
    IR_CALLSEEN = 10, IR_EXTERN = 11, IR_ROUTINE = 12, IR_ENDROUTINE = 13,
    IR_INIT = 14, IR_STMT = 15, IR_ENDSTMT = 16, IR_EXPR = 17, IR_COND = 18,
    IR_ELSE = 19, IR_ENDIF = 20, IR_WHILE = 21, IR_ENDWHILE = 22, IR_DO = 23,
    IR_DOBODY = 24, IR_DOCOND = 25, IR_FOR = 26, IR_FORCOND = 27,
    IR_ENDFOR = 28, IR_JUMPOUT = 29, IR_LABEL = 30, IR_GOTO = 31,
    IR_SWITCH = 32, IR_DEFAULT = 33, IR_CASE = 34, IR_ENDSWITCH = 35,
    IR_BLOCK = 36, IR_PIN = 37, IR_ENDBLOCK = 38, IR_RETURN = 39,
    IR_BESMWORD = 40, IR_BESMOP = 41, IR_ENDBESM = 42, IR_NAMES = 43,
    IR_LOCALS = 44;
