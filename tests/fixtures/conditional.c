#define STRINGIFY(x) #x
#define JOIN(a,b) a ## b
#define SCALE(x) \
    ((x) + 1)
const char* spelling=STRINGIFY(1+  2);
const char* fragment=STRINGIFY(1 +);
int JOIN(answer,_value)(int x){
#if FEATURE
    if(x){x=SCALE(x);}
#elif OTHER
    while(x){--x;}
#else
    x+=3;
#endif
    return x;
}
