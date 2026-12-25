/* A tiny vector library used to show static and shared libraries. */
#ifndef VEC_H
#define VEC_H

double vec_dot(const double *a, const double *b, int n);
double vec_norm(const double *a, int n);
void vec_scale(double *a, int n, double k);

#endif
