#define TEXT(x) \
 #x
const char *s=TEXT(a  +   b);
// cstyle:off
int   bad( ) {return 4;}
// cstyle:on
int good(){return 5;}
