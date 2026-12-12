template<class T,int N=0> struct Item{T value;};
template<class Sig> struct fn_holder{using type=Sig;};
template<class T,int N=0> T init(T value){return Item<T,N>{value}.value;}
template<class T,int N=0> T direct(T value){return init(Item<T,N>{value}.value);}
template<class T> struct PairBox{Item<T> first;Item<T> second;};
template<class T> PairBox<T> make_box(T v){return PairBox<T>{Item<T>{v},Item<T>{decltype(v){v}}};}
struct BaseItem{public: [[nodiscard]] virtual int code()const noexcept{return 1;} virtual ~BaseItem()=default;};
struct DerivedItem:BaseItem{public: [[nodiscard]] int code()const noexcept override{return 2;} [[nodiscard]] explicit DerivedItem(int v)noexcept:value{v}{} int value;};
int switch_block(int k){if(k>0)[[likely]]{switch(k){case 1:{return 10;} default:{return 20;}}}return 0;}
using CallbackSig=fn_holder<bool(int const&)>;
auto trailing_decl(int x) noexcept->decltype(x+1){return x+1;}
extern "C++"{inline int linkage_identity(int x){return x;}}
