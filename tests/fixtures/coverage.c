struct Pair{int x;int y;};
union Number{int i;float f;};
enum Mode{first,second};
int square(int x){return x*x;}
int (*select_op(void))(int){return square;}
struct Pair make(void){struct Pair p={.x=1,.y=2};return (struct Pair){.x=p.x,.y=_Generic(p.y,int:3,default:0)};}
typedef int Integer;
int converted(void *ptr){return *( Integer * ) ptr;}
