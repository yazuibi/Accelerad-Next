// CUDA replacement for the small row-major optixu matrices used by Accelerad.
#pragma once
template<int R,int C> struct Matrix {
    float a[R*C];
    __device__ float& operator[](int i){return a[i];}
    __device__ float operator[](int i)const{return a[i];}
    __device__ void setRow(int r,float3 v){
        a[r*C]=v.x; a[r*C+1]=v.y; a[r*C+2]=v.z;
    }
    __device__ float3 getRow(int r)const{return {a[r*C],a[r*C+1],a[r*C+2]};}
    static __device__ Matrix identity(){
        Matrix m={};
        for(int i=0;i<R;i++)m[i*C+i]=1;
        return m;
    }
    __device__ Matrix<C,R> transpose()const{
        Matrix<C,R> m;
        for(int i=0;i<R;i++)for(int j=0;j<C;j++)m[j*R+i]=a[i*C+j];
        return m;
    }
    __device__ Matrix& operator+=(const Matrix& b){for(int i=0;i<R*C;i++)a[i]+=b[i];return *this;}
    __device__ Matrix& operator*=(float b){for(int i=0;i<R*C;i++)a[i]*=b;return *this;}
};
template<int R,int C> RT_METHOD Matrix<R,C> operator*(float f,Matrix<R,C> a){return a*=f;}
template<int R,int C> RT_METHOD Matrix<R,C> operator+(Matrix<R,C> a,const Matrix<R,C>& b){return a+=b;}
template<int R,int C> RT_METHOD Matrix<R,C> operator-(Matrix<R,C> a,const Matrix<R,C>& b){return a+=-1.f*b;}
template<int R,int N,int C> RT_METHOD Matrix<R,C> operator*(const Matrix<R,N>& a,const Matrix<N,C>& b){
    Matrix<R,C> m={};
    for(int i=0;i<R;i++)for(int j=0;j<C;j++)
        for(int k=0;k<N;k++)m[C*i+j]+=a[i*N+k]*b[k*C+j];
    return m;
}
RT_METHOD float2 operator*(const Matrix<2,3>& m,float3 v){return {dot(m.getRow(0),v),dot(m.getRow(1),v)};}
