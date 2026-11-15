#ifndef SECP256K1_H
#define SECP256K1_H

#include "uint256.h"
#include "uint256_device.h"

typedef struct {
    uint256_t x, y, z;
} jacobian_point_t;

__device__ __forceinline__ jacobian_point_t point_infinity(void) {
    jacobian_point_t p;
    #pragma unroll
    for (int i = 0; i < 8; i++) {
        p.x.limbs[i] = 0;
        p.y.limbs[i] = 0;
        p.z.limbs[i] = 0;
    }
    return p;
}

__device__ __forceinline__ uint32_t is_infinity(const jacobian_point_t *p) {
    return u256_is_zero(&p->z);
}

/*
 * Point doubling in Jacobian coordinates.
 *   S  = 4*X*Y^2
 *   M  = 3*X^2
 *   X' = M^2 - 2S
 *   Y' = M*(S - X') - 8*Y^4
 *   Z' = 2*Y*Z
 */
__device__ void point_double(const jacobian_point_t *p, jacobian_point_t *r) {
    if (is_infinity(p)) {
        *r = *p;
        return;
    }

    uint256_t y2, xy2, s, m, x3, y4, y8, y3, z3;

    fp_sqr(&p->y, &y2);
    fp_mul(&p->x, &y2, &xy2);
    fp_dbl(&xy2, &xy2);       /* 2XY^2 */
    fp_dbl(&xy2, &s);         /* 4XY^2 */

    fp_sqr(&p->x, &m);
    fp_tri(&m, &m);           /* 3X^2 */

    fp_sqr(&m, &x3);
    fp_dbl(&s, &y4);
    fp_sub(&x3, &y4, &x3);    /* M^2 - 2S */

    fp_sqr(&y2, &y4);         /* Y^4 */
    fp_dbl(&y4, &y4);         /* 2Y^4 */
    fp_dbl(&y4, &y4);         /* 4Y^4 */
    fp_dbl(&y4, &y8);         /* 8Y^4 */

    fp_sub(&s, &x3, &y3);     /* S - X' */
    fp_mul(&m, &y3, &y3);     /* M*(S - X') */
    fp_sub(&y3, &y8, &y3);

    fp_mul(&p->y, &p->z, &z3);
    fp_dbl(&z3, &z3);         /* 2YZ */

    r->x = x3;
    r->y = y3;
    r->z = z3;
}

/*
 * Mixed addition: p1 (Jacobian) + q (affine, Z=1).
 *   U1 = X1,          U2 = qx*Z1^2
 *   S1 = Y1,          S2 = qy*Z1^3
 *   H  = U2-U1,       R  = S2-S1
 *   X3 = R^2 - H^3 - 2*U1*H^2
 *   Y3 = R*(U1*H^2 - X3) - S1*H^3
 *   Z3 = H*Z1
 */
__device__ void point_add_mixed(const jacobian_point_t *p1,
                                const uint256_t *qx, const uint256_t *qy,
                                jacobian_point_t *r) {
    if (is_infinity(p1)) {
        uint256_t one = {{1, 0, 0, 0, 0, 0, 0, 0}};
        r->x = *qx;
        r->y = *qy;
        r->z = one;
        return;
    }

    uint256_t z1_sq, z1_cu, u1, u2, s1, s2, h, rr;
    uint256_t h_sq, h_cu, u1_h_sq, x3, y3, z3;

    fp_sqr(&p1->z, &z1_sq);
    fp_mul(&z1_sq, &p1->z, &z1_cu);

    u1 = p1->x;
    fp_mul(qx, &z1_sq, &u2);
    s1 = p1->y;
    fp_mul(qy, &z1_cu, &s2);

    if (u256_eq(&u1, &u2)) {
        if (u256_eq(&s1, &s2)) {
            point_double(p1, r);
            return;
        }
        *r = point_infinity();
        return;
    }

    fp_sub(&u2, &u1, &h);
    fp_sub(&s2, &s1, &rr);

    fp_sqr(&h, &h_sq);
    fp_mul(&h_sq, &h, &h_cu);
    fp_mul(&u1, &h_sq, &u1_h_sq);

    fp_sqr(&rr, &x3);
    uint256_t two_u1_h_sq;
    fp_dbl(&u1_h_sq, &two_u1_h_sq);
    fp_sub(&x3, &h_cu, &x3);
    fp_sub(&x3, &two_u1_h_sq, &x3);

    fp_sub(&u1_h_sq, &x3, &y3);
    fp_mul(&rr, &y3, &y3);
    uint256_t s1_h_cu;
    fp_mul(&s1, &h_cu, &s1_h_cu);
    fp_sub(&y3, &s1_h_cu, &y3);

    fp_mul(&h, &p1->z, &z3);

    r->x = x3;
    r->y = y3;
    r->z = z3;
}

/*
 * Affine addition P + Q given lambda = (Qy-Py)/(Qx-Px):
 *   X3 = lambda^2 - Px - Qx
 *   Y3 = lambda*(Px - X3) - Py
 */
__device__ __forceinline__ void affine_add_with_sum(const uint256_t *px, const uint256_t *py,
                                       const uint256_t *sum_x,
                                       const uint256_t *lambda,
                                       uint256_t *rx, uint256_t *ry) {
    uint256_t x3, y3;
    fp_sqr(lambda, &x3);
    fp_sub(&x3, sum_x, &x3);
    fp_sub(px, &x3, &y3);
    fp_mul(lambda, &y3, &y3);
    fp_sub(&y3, py, &y3);

    *rx = x3;
    *ry = y3;
}

__device__ void affine_add_with_lambda(const uint256_t *px, const uint256_t *py,
                                       const uint256_t *qx, const uint256_t *lambda,
                                       uint256_t *rx, uint256_t *ry) {
    uint256_t sum_x;
    fp_add(px, qx, &sum_x);
    affine_add_with_sum(px,py,&sum_x,lambda,rx,ry);
}

#endif /* SECP256K1_H */
