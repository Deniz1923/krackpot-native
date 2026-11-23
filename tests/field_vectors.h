#ifndef FIELD_VECTORS_H
#define FIELD_VECTORS_H
#include "secp256k1.h"
/* Little-endian uint32 words; no native pointers or padding in the file. */
struct field_vector { uint32_t kind, input[40], expected[104]; };
static_assert(sizeof(field_vector)==580,"vector layout");

static __device__ void normalized(const jacobian_point_t *p, uint32_t *out) {
    out[16] = is_infinity(p);
    if (out[16]) return;
    uint256_t z, z2, x, y;
    fp_inv(&p->z,&z); fp_sqr(&z,&z2);
    fp_mul(&p->x,&z2,&x); fp_mul(&z2,&z,&z2); fp_mul(&p->y,&z2,&y);
    for(int j=0;j<8;j++){out[j]=x.limbs[j];out[j+8]=y.limbs[j];}
}

static __device__ void evaluate_field(const field_vector *v,uint32_t out[104]) {
    for(int j=0;j<104;j++)out[j]=0;
    uint256_t a,b,r;
    for(int j=0;j<8;j++){a.limbs[j]=v->input[j];b.limbs[j]=v->input[j+8];}
    if(v->kind==0){
        u256_mul(&a,&b,out);
        mod_p(v->input,&r);
        for(int j=0;j<8;j++)out[16+j]=r.limbs[j];
        fp_mul(&a,&b,&r);
        for(int j=0;j<8;j++)out[24+j]=r.limbs[j];
        uint256_t alias=a;fp_mul(&alias,&b,&alias);
        for(int j=0;j<8;j++)out[32+j]=alias.limbs[j];
        alias=b;fp_mul(&a,&alias,&alias);
        for(int j=0;j<8;j++)out[40+j]=alias.limbs[j];
        alias=a;fp_mul(&alias,&alias,&alias);
        for(int j=0;j<8;j++)out[48+j]=alias.limbs[j];
    }else if(v->kind==1){
        jacobian_point_t p,result;
        uint256_t qx,qy;
        for(int j=0;j<8;j++){
            p.x.limbs[j]=v->input[j];p.y.limbs[j]=v->input[j+8];p.z.limbs[j]=v->input[j+16];
            qx.limbs[j]=v->input[j+24];qy.limbs[j]=v->input[j+32];
        }
        point_double(&p,&result);normalized(&result,out);
        point_add_mixed(&p,&qx,&qy,&result);normalized(&result,out+17);
        jacobian_point_t alias=p;point_double(&alias,&alias);normalized(&alias,out+34);
        alias=p;point_add_mixed(&alias,&qx,&qy,&alias);normalized(&alias,out+51);
        out[84]=out[101]=1;
        if(!is_infinity(&p)){
            uint32_t affine[17]={0};normalized(&p,affine);
            uint256_t px,py,dx,dy,lambda,rx,ry;
            for(int j=0;j<8;j++){px.limbs[j]=affine[j];py.limbs[j]=affine[j+8];}
            if(!u256_eq(&px,&qx)){
                fp_sub(&qx,&px,&dx);fp_inv(&dx,&dx);fp_sub(&qy,&py,&dy);fp_mul(&dx,&dy,&lambda);
                affine_add_with_lambda(&px,&py,&qx,&lambda,&rx,&ry);
                for(int j=0;j<8;j++){out[68+j]=rx.limbs[j];out[76+j]=ry.limbs[j];}
                out[84]=0;
                affine_add_with_lambda(&px,&py,&qx,&lambda,&px,&py);
                for(int j=0;j<8;j++){out[85+j]=px.limbs[j];out[93+j]=py.limbs[j];}
                out[101]=0;
            }
        }
    }else if(v->kind==2){
        uint256_t qx,qy,dx,inv,sum,neg_py;
        for(int j=0;j<8;j++){qx.limbs[j]=v->input[16+j];qy.limbs[j]=v->input[24+j];}
        fp_sub(&qx,&a,&dx);fp_inv(&dx,&inv);
        fp_add(&a,&qx,&sum);fp_neg(&b,&neg_py);
        for(int sign=0;sign<2;sign++){
            uint256_t num,lambda,x,y;
            if(sign==0)fp_sub(&qy,&b,&num);
            else{
                #if KRACKPOT_POINT_SHARED
                fp_sub(&neg_py,&qy,&num);
                #else
                uint256_t neg_qy;fp_neg(&qy,&neg_qy);fp_sub(&neg_qy,&b,&num);
                #endif
            }
            fp_mul(&num,&inv,&lambda);
            #if KRACKPOT_POINT_SHARED
            affine_add_with_sum(&a,&b,&sum,&lambda,&x,&y);
            #else
            affine_add_with_lambda(&a,&b,&qx,&lambda,&x,&y);
            #endif
            for(int j=0;j<8;j++){out[17*sign+j]=x.limbs[j];out[17*sign+8+j]=y.limbs[j];}
            x=a;y=b;
            #if KRACKPOT_POINT_SHARED
            affine_add_with_sum(&x,&y,&sum,&lambda,&x,&y);
            #else
            affine_add_with_lambda(&x,&y,&qx,&lambda,&x,&y);
            #endif
            for(int j=0;j<8;j++){out[34+17*sign+j]=x.limbs[j];out[42+17*sign+j]=y.limbs[j];}
        }
    }else{
        uint256_t t;
        fp_add(&a,&b,&r);for(int j=0;j<8;j++)out[j]=r.limbs[j];
        t=a;fp_add(&t,&b,&t);for(int j=0;j<8;j++)out[8+j]=t.limbs[j];
        t=b;fp_add(&a,&t,&t);for(int j=0;j<8;j++)out[16+j]=t.limbs[j];
        t=a;fp_add(&t,&t,&t);for(int j=0;j<8;j++)out[24+j]=t.limbs[j];
        fp_sub(&a,&b,&r);for(int j=0;j<8;j++)out[32+j]=r.limbs[j];
        t=a;fp_sub(&t,&b,&t);for(int j=0;j<8;j++)out[40+j]=t.limbs[j];
        t=b;fp_sub(&a,&t,&t);for(int j=0;j<8;j++)out[48+j]=t.limbs[j];
        t=a;fp_sub(&t,&t,&t);for(int j=0;j<8;j++)out[56+j]=t.limbs[j];
        fp_neg(&a,&r);for(int j=0;j<8;j++)out[64+j]=r.limbs[j];
        t=a;fp_neg(&t,&t);for(int j=0;j<8;j++)out[72+j]=t.limbs[j];
        fp_dbl(&a,&r);for(int j=0;j<8;j++)out[80+j]=r.limbs[j];
        fp_tri(&a,&r);for(int j=0;j<8;j++)out[88+j]=r.limbs[j];
    }
}
#endif
