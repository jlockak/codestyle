#include <vector>
#include <utility>
namespace demo{struct Widget{public:Widget(int x):value{x}{} int operator+(int n)const{return value+n;} private:int value;};
template<class T>concept Addable=requires(T x){{x+x};x+x;};
template<class T>requires Addable<T> T double_it(T x){return x+x;}
int pick(int a,std::pair<int,int> p){return a+p.first;}
[[nodiscard]] int use(const std::vector<std::vector<int>>& v){auto [a,b]=std::pair{1,2};auto f=[a](int n){return a+n;};return pick(f(v[0][0]+b),std::pair{a,b});}
}
