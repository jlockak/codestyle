#define API(T) extern T
typedef struct Object Object;
API(Object *) load(Object *,const char *);
typedef Object *(*Callback)(Object *, Object *);
API(Object) *retrieve(Object *);
unsigned long object_ptr_size(void){return sizeof (Object *) * 2;}
Object volatile *cast_volatile_ptr(void *p){return (Object volatile *)p;}
