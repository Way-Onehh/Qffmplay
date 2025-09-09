#ifndef CHECK_CRETURN_H
#define CHECK_CRETURN_H
#include <functional>
#include <libavutil/error.h>
#include <qdebug.h>
#include <stdexcept>

template <typename  T>
class e_c
{
public:
    e_c _measage(int line,std::string_view file,std::function<bool(const  T& a)> pred)
    {
        line_ = line; 
        file_ = file; 
        pred_ = pred;
        return *this;
    }

    T operator= (T ret )
    {
        if(pred_(ret))
        {
            auto str = av_err2str(ret); 
            qDebug()<<"file:"<<file_<<":"<<line_<<":error:"<<str<<"\n";
            throw std::runtime_error(str);
        }
        return ret;
    }
private:
   int line_;
   std::string_view file_;
   std::function<bool(T a)> pred_;
};

#define THROW 
#define CHECK_CALL()  THROW  e_c<int>()._measage(__LINE__,__FILE__,[](const int &i){return i<0;})
#endif