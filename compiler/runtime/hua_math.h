/* hua_math.h: exp, log, log2, log10, pow, sin, cos, tan, asin, acos, atan, atan2 for the runtime (included by hua_rt.c only).

   Why: every system's math library rounds the last digit its own way, so the same program printed different numbers on Windows,
   Linux and macOS. These functions use only operations that IEEE 754 fixes to the last bit (+ - * / sqrt floor and integer work),
   so every compiler gives the same bits, as long as it may not fuse a*b+c into one step: hua_rt.h turns that off, and the launchers
   pass -ffp-contract=off. No function here may use fma, long double or a function of the system library other than sqrt/floor/fabs.
   compiler/tests/math_bits holds the exact results; a change of any last digit is a change of the language.

   Origin (full licence texts: NOTICE in the repository root):
   - pow, its tables, sin/cos/tan kernels and the pi/2 reduction: musl libc 1.2 (src/math), MIT, Copyright (c) 2005-2020 Rich Felker, et al.
       pow and tables:            Copyright (c) 2018, Arm Limited. SPDX-License-Identifier: MIT
       kernels and pi/2 reduction: FreeBSD msun, with the notice below
   - sin, cos, tan, asin, acos, atan, atan2: from the Zig standard library's port of the same musl files, MIT, Copyright (c) Zig contributors
   - changes for Hooah: exp, log, log2 and log10 are built from the two halves of pow (which carry about 68 bits), exception flags and
     signalling NaNs are left out, and the branches for fma and long double are gone.

   ====================================================
   Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
   Copyright 2004 Sun Microsystems, Inc.  All Rights Reserved.

   Developed at SunSoft, a Sun Microsystems, Inc. business.
   Permission to use, copy, modify, and distribute this
   software is freely granted, provided that this notice
   is preserved.
   ==================================================== */
#ifndef HUA_MATH_H
#define HUA_MATH_H

#include <math.h>
#include <stdint.h>
#include <string.h>

static inline uint64_t hm_bits(double x) { uint64_t u; memcpy(&u, &x, sizeof u); return u; }
static inline double hm_dbl(uint64_t u) { double x; memcpy(&x, &u, sizeof x); return x; }
static inline uint32_t hm_top12(double x) { return (uint32_t)(hm_bits(x) >> 52); }
static inline uint32_t hm_high(double x) { return (uint32_t)(hm_bits(x) >> 32); }
static inline double hm_cut32(double x) { return hm_dbl(hm_bits(x) & 0xffffffff00000000ULL); }   /* the low 32 bits cleared */
static inline double hm_pow2(int n) { return hm_dbl((uint64_t)(0x3ff + n) << 52); }   /* 2^n for a normal result */
#define HM_INF hm_dbl(0x7ff0000000000000ULL)
#define HM_NAN hm_dbl(0x7ff8000000000000ULL)

/* ---- exp, log and pow (musl src/math/pow.c, exp_data.c, pow_data.c) ---- */

/* 2^(k/128) ~= H[k]*(1 + T[k]); tab[2k] = bits of T[k], tab[2k+1] = bits of H[k] - (k << 52)/128 */
static const uint64_t hm_exp_tab[256] = {
    0x0ULL, 0x3ff0000000000000ULL,
    0x3c9b3b4f1a88bf6eULL, 0x3feff63da9fb3335ULL,
    0xbc7160139cd8dc5dULL, 0x3fefec9a3e778061ULL,
    0xbc905e7a108766d1ULL, 0x3fefe315e86e7f85ULL,
    0x3c8cd2523567f613ULL, 0x3fefd9b0d3158574ULL,
    0xbc8bce8023f98efaULL, 0x3fefd06b29ddf6deULL,
    0x3c60f74e61e6c861ULL, 0x3fefc74518759bc8ULL,
    0x3c90a3e45b33d399ULL, 0x3fefbe3ecac6f383ULL,
    0x3c979aa65d837b6dULL, 0x3fefb5586cf9890fULL,
    0x3c8eb51a92fdeffcULL, 0x3fefac922b7247f7ULL,
    0x3c3ebe3d702f9cd1ULL, 0x3fefa3ec32d3d1a2ULL,
    0xbc6a033489906e0bULL, 0x3fef9b66affed31bULL,
    0xbc9556522a2fbd0eULL, 0x3fef9301d0125b51ULL,
    0xbc5080ef8c4eea55ULL, 0x3fef8abdc06c31ccULL,
    0xbc91c923b9d5f416ULL, 0x3fef829aaea92de0ULL,
    0x3c80d3e3e95c55afULL, 0x3fef7a98c8a58e51ULL,
    0xbc801b15eaa59348ULL, 0x3fef72b83c7d517bULL,
    0xbc8f1ff055de323dULL, 0x3fef6af9388c8deaULL,
    0x3c8b898c3f1353bfULL, 0x3fef635beb6fcb75ULL,
    0xbc96d99c7611eb26ULL, 0x3fef5be084045cd4ULL,
    0x3c9aecf73e3a2f60ULL, 0x3fef54873168b9aaULL,
    0xbc8fe782cb86389dULL, 0x3fef4d5022fcd91dULL,
    0x3c8a6f4144a6c38dULL, 0x3fef463b88628cd6ULL,
    0x3c807a05b0e4047dULL, 0x3fef3f49917ddc96ULL,
    0x3c968efde3a8a894ULL, 0x3fef387a6e756238ULL,
    0x3c875e18f274487dULL, 0x3fef31ce4fb2a63fULL,
    0x3c80472b981fe7f2ULL, 0x3fef2b4565e27cddULL,
    0xbc96b87b3f71085eULL, 0x3fef24dfe1f56381ULL,
    0x3c82f7e16d09ab31ULL, 0x3fef1e9df51fdee1ULL,
    0xbc3d219b1a6fbffaULL, 0x3fef187fd0dad990ULL,
    0x3c8b3782720c0ab4ULL, 0x3fef1285a6e4030bULL,
    0x3c6e149289cecb8fULL, 0x3fef0cafa93e2f56ULL,
    0x3c834d754db0abb6ULL, 0x3fef06fe0a31b715ULL,
    0x3c864201e2ac744cULL, 0x3fef0170fc4cd831ULL,
    0x3c8fdd395dd3f84aULL, 0x3feefc08b26416ffULL,
    0xbc86a3803b8e5b04ULL, 0x3feef6c55f929ff1ULL,
    0xbc924aedcc4b5068ULL, 0x3feef1a7373aa9cbULL,
    0xbc9907f81b512d8eULL, 0x3feeecae6d05d866ULL,
    0xbc71d1e83e9436d2ULL, 0x3feee7db34e59ff7ULL,
    0xbc991919b3ce1b15ULL, 0x3feee32dc313a8e5ULL,
    0x3c859f48a72a4c6dULL, 0x3feedea64c123422ULL,
    0xbc9312607a28698aULL, 0x3feeda4504ac801cULL,
    0xbc58a78f4817895bULL, 0x3feed60a21f72e2aULL,
    0xbc7c2c9b67499a1bULL, 0x3feed1f5d950a897ULL,
    0x3c4363ed60c2ac11ULL, 0x3feece086061892dULL,
    0x3c9666093b0664efULL, 0x3feeca41ed1d0057ULL,
    0x3c6ecce1daa10379ULL, 0x3feec6a2b5c13cd0ULL,
    0x3c93ff8e3f0f1230ULL, 0x3feec32af0d7d3deULL,
    0x3c7690cebb7aafb0ULL, 0x3feebfdad5362a27ULL,
    0x3c931dbdeb54e077ULL, 0x3feebcb299fddd0dULL,
    0xbc8f94340071a38eULL, 0x3feeb9b2769d2ca7ULL,
    0xbc87deccdc93a349ULL, 0x3feeb6daa2cf6642ULL,
    0xbc78dec6bd0f385fULL, 0x3feeb42b569d4f82ULL,
    0xbc861246ec7b5cf6ULL, 0x3feeb1a4ca5d920fULL,
    0x3c93350518fdd78eULL, 0x3feeaf4736b527daULL,
    0x3c7b98b72f8a9b05ULL, 0x3feead12d497c7fdULL,
    0x3c9063e1e21c5409ULL, 0x3feeab07dd485429ULL,
    0x3c34c7855019c6eaULL, 0x3feea9268a5946b7ULL,
    0x3c9432e62b64c035ULL, 0x3feea76f15ad2148ULL,
    0xbc8ce44a6199769fULL, 0x3feea5e1b976dc09ULL,
    0xbc8c33c53bef4da8ULL, 0x3feea47eb03a5585ULL,
    0xbc845378892be9aeULL, 0x3feea34634ccc320ULL,
    0xbc93cedd78565858ULL, 0x3feea23882552225ULL,
    0x3c5710aa807e1964ULL, 0x3feea155d44ca973ULL,
    0xbc93b3efbf5e2228ULL, 0x3feea09e667f3bcdULL,
    0xbc6a12ad8734b982ULL, 0x3feea012750bdabfULL,
    0xbc6367efb86da9eeULL, 0x3fee9fb23c651a2fULL,
    0xbc80dc3d54e08851ULL, 0x3fee9f7df9519484ULL,
    0xbc781f647e5a3ecfULL, 0x3fee9f75e8ec5f74ULL,
    0xbc86ee4ac08b7db0ULL, 0x3fee9f9a48a58174ULL,
    0xbc8619321e55e68aULL, 0x3fee9feb564267c9ULL,
    0x3c909ccb5e09d4d3ULL, 0x3feea0694fde5d3fULL,
    0xbc7b32dcb94da51dULL, 0x3feea11473eb0187ULL,
    0x3c94ecfd5467c06bULL, 0x3feea1ed0130c132ULL,
    0x3c65ebe1abd66c55ULL, 0x3feea2f336cf4e62ULL,
    0xbc88a1c52fb3cf42ULL, 0x3feea427543e1a12ULL,
    0xbc9369b6f13b3734ULL, 0x3feea589994cce13ULL,
    0xbc805e843a19ff1eULL, 0x3feea71a4623c7adULL,
    0xbc94d450d872576eULL, 0x3feea8d99b4492edULL,
    0x3c90ad675b0e8a00ULL, 0x3feeaac7d98a6699ULL,
    0x3c8db72fc1f0eab4ULL, 0x3feeace5422aa0dbULL,
    0xbc65b6609cc5e7ffULL, 0x3feeaf3216b5448cULL,
    0x3c7bf68359f35f44ULL, 0x3feeb1ae99157736ULL,
    0xbc93091fa71e3d83ULL, 0x3feeb45b0b91ffc6ULL,
    0xbc5da9b88b6c1e29ULL, 0x3feeb737b0cdc5e5ULL,
    0xbc6c23f97c90b959ULL, 0x3feeba44cbc8520fULL,
    0xbc92434322f4f9aaULL, 0x3feebd829fde4e50ULL,
    0xbc85ca6cd7668e4bULL, 0x3feec0f170ca07baULL,
    0x3c71affc2b91ce27ULL, 0x3feec49182a3f090ULL,
    0x3c6dd235e10a73bbULL, 0x3feec86319e32323ULL,
    0xbc87c50422622263ULL, 0x3feecc667b5de565ULL,
    0x3c8b1c86e3e231d5ULL, 0x3feed09bec4a2d33ULL,
    0xbc91bbd1d3bcbb15ULL, 0x3feed503b23e255dULL,
    0x3c90cc319cee31d2ULL, 0x3feed99e1330b358ULL,
    0x3c8469846e735ab3ULL, 0x3feede6b5579fdbfULL,
    0xbc82dfcd978e9db4ULL, 0x3feee36bbfd3f37aULL,
    0x3c8c1a7792cb3387ULL, 0x3feee89f995ad3adULL,
    0xbc907b8f4ad1d9faULL, 0x3feeee07298db666ULL,
    0xbc55c3d956dcaebaULL, 0x3feef3a2b84f15fbULL,
    0xbc90a40e3da6f640ULL, 0x3feef9728de5593aULL,
    0xbc68d6f438ad9334ULL, 0x3feeff76f2fb5e47ULL,
    0xbc91eee26b588a35ULL, 0x3fef05b030a1064aULL,
    0x3c74ffd70a5fddcdULL, 0x3fef0c1e904bc1d2ULL,
    0xbc91bdfbfa9298acULL, 0x3fef12c25bd71e09ULL,
    0x3c736eae30af0cb3ULL, 0x3fef199bdd85529cULL,
    0x3c8ee3325c9ffd94ULL, 0x3fef20ab5fffd07aULL,
    0x3c84e08fd10959acULL, 0x3fef27f12e57d14bULL,
    0x3c63cdaf384e1a67ULL, 0x3fef2f6d9406e7b5ULL,
    0x3c676b2c6c921968ULL, 0x3fef3720dcef9069ULL,
    0xbc808a1883ccb5d2ULL, 0x3fef3f0b555dc3faULL,
    0xbc8fad5d3ffffa6fULL, 0x3fef472d4a07897cULL,
    0xbc900dae3875a949ULL, 0x3fef4f87080d89f2ULL,
    0x3c74a385a63d07a7ULL, 0x3fef5818dcfba487ULL,
    0xbc82919e2040220fULL, 0x3fef60e316c98398ULL,
    0x3c8e5a50d5c192acULL, 0x3fef69e603db3285ULL,
    0x3c843a59ac016b4bULL, 0x3fef7321f301b460ULL,
    0xbc82d52107b43e1fULL, 0x3fef7c97337b9b5fULL,
    0xbc892ab93b470dc9ULL, 0x3fef864614f5a129ULL,
    0x3c74b604603a88d3ULL, 0x3fef902ee78b3ff6ULL,
    0x3c83c5ec519d7271ULL, 0x3fef9a51fbc74c83ULL,
    0xbc8ff7128fd391f0ULL, 0x3fefa4afa2a490daULL,
    0xbc8dae98e223747dULL, 0x3fefaf482d8e67f1ULL,
    0x3c8ec3bc41aa2008ULL, 0x3fefba1bee615a27ULL,
    0x3c842b94c3a9eb32ULL, 0x3fefc52b376bba97ULL,
    0x3c8a64a931d185eeULL, 0x3fefd0765b6e4540ULL,
    0xbc8e37bae43be3edULL, 0x3fefdbfdad9cbe14ULL,
    0x3c77893b4d91cd9dULL, 0x3fefe7c1819e90d8ULL,
    0x3c5305c14160cc89ULL, 0x3feff3c22b8f71f1ULL,
};

/* {1/c, log(c) rounded to 2^-43, the rest of log(c)}; 1/c has so few bits that z/c - 1 is exact */
static const struct { double invc, logc, logctail; } hm_log_tab[128] = {
    {0x1.6ap+0, -0x1.62c82f2b9c8p-2, 0x1.ab4242837568p-48},
    {0x1.68p+0, -0x1.5d1bdbf5808p-2, -0x1.ca508d8e0f72p-46},
    {0x1.66p+0, -0x1.57677174558p-2, -0x1.362a4d5b6506dp-45},
    {0x1.64p+0, -0x1.51aad872df8p-2, -0x1.684e49eb067d5p-49},
    {0x1.62p+0, -0x1.4be5f957778p-2, -0x1.41b6993293eep-47},
    {0x1.6p+0, -0x1.4618bc21c6p-2, 0x1.3d82f484c84ccp-46},
    {0x1.5ep+0, -0x1.404308686a8p-2, 0x1.c42f3ed820b3ap-50},
    {0x1.5cp+0, -0x1.3a64c556948p-2, 0x1.0b1c68651946p-45},
    {0x1.5ap+0, -0x1.347dd9a988p-2, 0x1.5594dd4c58092p-45},
    {0x1.58p+0, -0x1.2e8e2bae12p-2, 0x1.67b1e99b72bd8p-45},
    {0x1.56p+0, -0x1.2895a13de88p-2, 0x1.5ca14b6cfb03fp-46},
    {0x1.56p+0, -0x1.2895a13de88p-2, 0x1.5ca14b6cfb03fp-46},
    {0x1.54p+0, -0x1.22941fbcf78p-2, -0x1.65a242853da76p-46},
    {0x1.52p+0, -0x1.1c898c16998p-2, -0x1.fafbc68e75404p-46},
    {0x1.5p+0, -0x1.1675cababa8p-2, 0x1.f1fc63382a8fp-46},
    {0x1.4ep+0, -0x1.1058bf9ae48p-2, -0x1.6a8c4fd055a66p-45},
    {0x1.4cp+0, -0x1.0a324e2739p-2, -0x1.c6bee7ef4030ep-47},
    {0x1.4ap+0, -0x1.0402594b4dp-2, -0x1.036b89ef42d7fp-48},
    {0x1.4ap+0, -0x1.0402594b4dp-2, -0x1.036b89ef42d7fp-48},
    {0x1.48p+0, -0x1.fb9186d5e4p-3, 0x1.d572aab993c87p-47},
    {0x1.46p+0, -0x1.ef0adcbdc6p-3, 0x1.b26b79c86af24p-45},
    {0x1.44p+0, -0x1.e27076e2afp-3, -0x1.72f4f543fff1p-46},
    {0x1.42p+0, -0x1.d5c216b4fcp-3, 0x1.1ba91bbca681bp-45},
    {0x1.4p+0, -0x1.c8ff7c79aap-3, 0x1.7794f689f8434p-45},
    {0x1.4p+0, -0x1.c8ff7c79aap-3, 0x1.7794f689f8434p-45},
    {0x1.3ep+0, -0x1.bc286742d9p-3, 0x1.94eb0318bb78fp-46},
    {0x1.3cp+0, -0x1.af3c94e80cp-3, 0x1.a4e633fcd9066p-52},
    {0x1.3ap+0, -0x1.a23bc1fe2bp-3, -0x1.58c64dc46c1eap-45},
    {0x1.3ap+0, -0x1.a23bc1fe2bp-3, -0x1.58c64dc46c1eap-45},
    {0x1.38p+0, -0x1.9525a9cf45p-3, -0x1.ad1d904c1d4e3p-45},
    {0x1.36p+0, -0x1.87fa06520dp-3, 0x1.bbdbf7fdbfa09p-45},
    {0x1.34p+0, -0x1.7ab890210ep-3, 0x1.bdb9072534a58p-45},
    {0x1.34p+0, -0x1.7ab890210ep-3, 0x1.bdb9072534a58p-45},
    {0x1.32p+0, -0x1.6d60fe719dp-3, -0x1.0e46aa3b2e266p-46},
    {0x1.3p+0, -0x1.5ff3070a79p-3, -0x1.e9e439f105039p-46},
    {0x1.3p+0, -0x1.5ff3070a79p-3, -0x1.e9e439f105039p-46},
    {0x1.2ep+0, -0x1.526e5e3a1bp-3, -0x1.0de8b90075b8fp-45},
    {0x1.2cp+0, -0x1.44d2b6ccb8p-3, 0x1.70cc16135783cp-46},
    {0x1.2cp+0, -0x1.44d2b6ccb8p-3, 0x1.70cc16135783cp-46},
    {0x1.2ap+0, -0x1.371fc201e9p-3, 0x1.178864d27543ap-48},
    {0x1.28p+0, -0x1.29552f81ffp-3, -0x1.48d301771c408p-45},
    {0x1.26p+0, -0x1.1b72ad52f6p-3, -0x1.e80a41811a396p-45},
    {0x1.26p+0, -0x1.1b72ad52f6p-3, -0x1.e80a41811a396p-45},
    {0x1.24p+0, -0x1.0d77e7cd09p-3, 0x1.a699688e85bf4p-47},
    {0x1.24p+0, -0x1.0d77e7cd09p-3, 0x1.a699688e85bf4p-47},
    {0x1.22p+0, -0x1.fec9131dbep-4, -0x1.575545ca333f2p-45},
    {0x1.2p+0, -0x1.e27076e2bp-4, 0x1.a342c2af0003cp-45},
    {0x1.2p+0, -0x1.e27076e2bp-4, 0x1.a342c2af0003cp-45},
    {0x1.1ep+0, -0x1.c5e548f5bcp-4, -0x1.d0c57585fbe06p-46},
    {0x1.1cp+0, -0x1.a926d3a4aep-4, 0x1.53935e85baac8p-45},
    {0x1.1cp+0, -0x1.a926d3a4aep-4, 0x1.53935e85baac8p-45},
    {0x1.1ap+0, -0x1.8c345d631ap-4, 0x1.37c294d2f5668p-46},
    {0x1.1ap+0, -0x1.8c345d631ap-4, 0x1.37c294d2f5668p-46},
    {0x1.18p+0, -0x1.6f0d28ae56p-4, -0x1.69737c93373dap-45},
    {0x1.16p+0, -0x1.51b073f062p-4, 0x1.f025b61c65e57p-46},
    {0x1.16p+0, -0x1.51b073f062p-4, 0x1.f025b61c65e57p-46},
    {0x1.14p+0, -0x1.341d7961bep-4, 0x1.c5edaccf913dfp-45},
    {0x1.14p+0, -0x1.341d7961bep-4, 0x1.c5edaccf913dfp-45},
    {0x1.12p+0, -0x1.16536eea38p-4, 0x1.47c5e768fa309p-46},
    {0x1.1p+0, -0x1.f0a30c0118p-5, 0x1.d599e83368e91p-45},
    {0x1.1p+0, -0x1.f0a30c0118p-5, 0x1.d599e83368e91p-45},
    {0x1.0ep+0, -0x1.b42dd71198p-5, 0x1.c827ae5d6704cp-46},
    {0x1.0ep+0, -0x1.b42dd71198p-5, 0x1.c827ae5d6704cp-46},
    {0x1.0cp+0, -0x1.77458f632cp-5, -0x1.cfc4634f2a1eep-45},
    {0x1.0cp+0, -0x1.77458f632cp-5, -0x1.cfc4634f2a1eep-45},
    {0x1.0ap+0, -0x1.39e87b9fecp-5, 0x1.502b7f526feaap-48},
    {0x1.0ap+0, -0x1.39e87b9fecp-5, 0x1.502b7f526feaap-48},
    {0x1.08p+0, -0x1.f829b0e78p-6, -0x1.980267c7e09e4p-45},
    {0x1.08p+0, -0x1.f829b0e78p-6, -0x1.980267c7e09e4p-45},
    {0x1.06p+0, -0x1.7b91b07d58p-6, -0x1.88d5493faa639p-45},
    {0x1.04p+0, -0x1.fc0a8b0fcp-7, -0x1.f1e7cf6d3a69cp-50},
    {0x1.04p+0, -0x1.fc0a8b0fcp-7, -0x1.f1e7cf6d3a69cp-50},
    {0x1.02p+0, -0x1.fe02a6b1p-8, -0x1.9e23f0dda40e4p-46},
    {0x1.02p+0, -0x1.fe02a6b1p-8, -0x1.9e23f0dda40e4p-46},
    {0x1p+0, 0x0p+0, 0x0p+0},
    {0x1p+0, 0x0p+0, 0x0p+0},
    {0x1.fcp-1, 0x1.010157589p-7, -0x1.0c76b999d2be8p-46},
    {0x1.f8p-1, 0x1.0205658938p-6, -0x1.3dc5b06e2f7d2p-45},
    {0x1.f4p-1, 0x1.8492528c9p-6, -0x1.aa0ba325a0c34p-45},
    {0x1.fp-1, 0x1.0415d89e74p-5, 0x1.111c05cf1d753p-47},
    {0x1.ecp-1, 0x1.466aed42ep-5, -0x1.c167375bdfd28p-45},
    {0x1.e8p-1, 0x1.894aa149fcp-5, -0x1.97995d05a267dp-46},
    {0x1.e4p-1, 0x1.ccb73cdddcp-5, -0x1.a68f247d82807p-46},
    {0x1.e2p-1, 0x1.eea31c006cp-5, -0x1.e113e4fc93b7bp-47},
    {0x1.dep-1, 0x1.1973bd1466p-4, -0x1.5325d560d9e9bp-45},
    {0x1.dap-1, 0x1.3bdf5a7d1ep-4, 0x1.cc85ea5db4ed7p-45},
    {0x1.d6p-1, 0x1.5e95a4d97ap-4, -0x1.c69063c5d1d1ep-45},
    {0x1.d4p-1, 0x1.700d30aeacp-4, 0x1.c1e8da99ded32p-49},
    {0x1.dp-1, 0x1.9335e5d594p-4, 0x1.3115c3abd47dap-45},
    {0x1.ccp-1, 0x1.b6ac88dad6p-4, -0x1.390802bf768e5p-46},
    {0x1.cap-1, 0x1.c885801bc4p-4, 0x1.646d1c65aacd3p-45},
    {0x1.c6p-1, 0x1.ec739830a2p-4, -0x1.dc068afe645ep-45},
    {0x1.c4p-1, 0x1.fe89139dbep-4, -0x1.534d64fa10afdp-45},
    {0x1.cp-1, 0x1.1178e8227ep-3, 0x1.1ef78ce2d07f2p-45},
    {0x1.bep-1, 0x1.1aa2b7e23fp-3, 0x1.ca78e44389934p-45},
    {0x1.bap-1, 0x1.2d1610c868p-3, 0x1.39d6ccb81b4a1p-47},
    {0x1.b8p-1, 0x1.365fcb0159p-3, 0x1.62fa8234b7289p-51},
    {0x1.b4p-1, 0x1.4913d8333bp-3, 0x1.5837954fdb678p-45},
    {0x1.b2p-1, 0x1.527e5e4a1bp-3, 0x1.633e8e5697dc7p-45},
    {0x1.aep-1, 0x1.6574ebe8c1p-3, 0x1.9cf8b2c3c2e78p-46},
    {0x1.acp-1, 0x1.6f0128b757p-3, -0x1.5118de59c21e1p-45},
    {0x1.aap-1, 0x1.7898d85445p-3, -0x1.c661070914305p-46},
    {0x1.a6p-1, 0x1.8beafeb39p-3, -0x1.73d54aae92cd1p-47},
    {0x1.a4p-1, 0x1.95a5adcf7p-3, 0x1.7f22858a0ff6fp-47},
    {0x1.ap-1, 0x1.a93ed3c8aep-3, -0x1.8724350562169p-45},
    {0x1.9ep-1, 0x1.b31d8575bdp-3, -0x1.c358d4eace1aap-47},
    {0x1.9cp-1, 0x1.bd087383bep-3, -0x1.d4bc4595412b6p-45},
    {0x1.9ap-1, 0x1.c6ffbc6f01p-3, -0x1.1ec72c5962bd2p-48},
    {0x1.96p-1, 0x1.db13db0d49p-3, -0x1.aff2af715b035p-45},
    {0x1.94p-1, 0x1.e530effe71p-3, 0x1.212276041f43p-51},
    {0x1.92p-1, 0x1.ef5ade4ddp-3, -0x1.a211565bb8e11p-51},
    {0x1.9p-1, 0x1.f991c6cb3bp-3, 0x1.bcbecca0cdf3p-46},
    {0x1.8cp-1, 0x1.07138604d58p-2, 0x1.89cdb16ed4e91p-48},
    {0x1.8ap-1, 0x1.0c42d67616p-2, 0x1.7188b163ceae9p-45},
    {0x1.88p-1, 0x1.1178e8227e8p-2, -0x1.c210e63a5f01cp-45},
    {0x1.86p-1, 0x1.16b5ccbacf8p-2, 0x1.b9acdf7a51681p-45},
    {0x1.84p-1, 0x1.1bf99635a68p-2, 0x1.ca6ed5147bdb7p-45},
    {0x1.82p-1, 0x1.214456d0eb8p-2, 0x1.a87deba46baeap-47},
    {0x1.7ep-1, 0x1.2bef07cdc9p-2, 0x1.a9cfa4a5004f4p-45},
    {0x1.7cp-1, 0x1.314f1e1d36p-2, -0x1.8e27ad3213cb8p-45},
    {0x1.7ap-1, 0x1.36b6776be1p-2, 0x1.16ecdb0f177c8p-46},
    {0x1.78p-1, 0x1.3c25277333p-2, 0x1.83b54b606bd5cp-46},
    {0x1.76p-1, 0x1.419b423d5e8p-2, 0x1.8e436ec90e09dp-47},
    {0x1.74p-1, 0x1.4718dc271c8p-2, -0x1.f27ce0967d675p-45},
    {0x1.72p-1, 0x1.4c9e09e173p-2, -0x1.e20891b0ad8a4p-45},
    {0x1.7p-1, 0x1.522ae0738ap-2, 0x1.ebe708164c759p-45},
    {0x1.6ep-1, 0x1.57bf753c8dp-2, 0x1.fadedee5d40efp-46},
    {0x1.6cp-1, 0x1.5d5bddf596p-2, -0x1.a0b2a08a465dcp-47},
};

/* y + *tail = log(x), y rounded, with about 15 more bits in *tail. ix is the bits of x, a subnormal normalized with a negative
   exponent. Relative error 1.5 * 2^-68. */
static inline double hm_log_inline(uint64_t ix, double* tail) {
    const double A0 = -0x1p-1, A1 = 0x1.555555555556p-2 * -2, A2 = -0x1.0000000000006p-2 * -2, A3 = 0x1.999999959554ep-3 * 4,
                 A4 = -0x1.555555529a47ap-3 * 4, A5 = 0x1.2495b9b4845e9p-3 * -8, A6 = -0x1.0002b8b263fc3p-3 * -8;
    /* x = 2^k z, z in [OFF, 2*OFF), split into 128 intervals; c is near the centre of the one that holds z */
    uint64_t tmp = ix - 0x3fe6955500000000ULL;
    int i = (int)((tmp >> 45) % 128);
    int k = (int)((int64_t)tmp >> 52);
    uint64_t iz = ix - (tmp & 0xfff0000000000000ULL);
    double z = hm_dbl(iz), kd = (double)k;
    double invc = hm_log_tab[i].invc, logc = hm_log_tab[i].logc, logctail = hm_log_tab[i].logctail;
    /* r = z/c - 1, split so that rhi, rlo and rhi*rhi are exact */
    double zhi = hm_dbl((iz + (1ULL << 31)) & 0xffffffff00000000ULL), zlo = z - zhi;
    double rhi = zhi * invc - 1.0, rlo = zlo * invc, r = rhi + rlo;
    /* k*ln2 + log(c) + r */
    double t1 = kd * 0x1.62e42fefa3800p-1 + logc, t2 = t1 + r;
    double lo1 = kd * 0x1.ef35793c76730p-45 + logctail, lo2 = t1 - t2 + r;
    /* ... + A0*r*r */
    double ar = A0 * r, ar2 = r * ar, ar3 = r * ar2, arhi = A0 * rhi, arhi2 = rhi * arhi;
    double hi = t2 + arhi2, lo3 = rlo * (ar + arhi), lo4 = t2 - hi + arhi2;
    double p = ar3 * (A1 + r * A2 + ar2 * (A3 + r * A4 + ar2 * (A5 + r * A6)));
    double lo = lo1 + lo2 + lo3 + lo4 + p, y = hi + lo;
    *tail = hi - y + lo;
    return y;
}

/* scale*(1+tmp) where the exponent in sbits may have run over: ki > 0 may overflow, ki < 0 may underflow */
static double hm_exp_special(double tmp, uint64_t sbits, uint64_t ki) {
    double scale, y;
    if ((ki & 0x80000000) == 0) {
        sbits -= 1009ULL << 52;
        scale = hm_dbl(sbits);
        return 0x1p1009 * (scale + scale * tmp);
    }
    sbits += 1022ULL << 52;
    scale = hm_dbl(sbits);
    y = scale + scale * tmp;
    if (fabs(y) < 1.0) {   /* round to the right precision before scaling into the subnormal range, so nothing is rounded twice */
        double hi, lo, one = y < 0.0 ? -1.0 : 1.0;
        lo = scale - y + scale * tmp;
        hi = one + y;
        lo = one - hi + y + lo;
        y = (hi + lo) - one;
        if (y == 0.0) y = hm_dbl(sbits & 0x8000000000000000ULL);
    }
    return 0x1p-1022 * y;
}

#define HM_SIGN_BIAS (0x800u << 7)
/* sign*exp(x + xtail), |xtail| < 2^-15 and |xtail| <= |x|; sign_bias is HM_SIGN_BIAS (negative) or 0. x is finite. */
static inline double hm_exp_inline(double x, double xtail, uint32_t sign_bias) {
    const double C2 = 0x1.ffffffffffdbdp-2, C3 = 0x1.555555555543cp-3, C4 = 0x1.55555cf172b91p-5, C5 = 0x1.1111167a4d017p-7;
    uint32_t abstop = hm_top12(x) & 0x7ff;
    uint64_t ki, idx, sbits;
    double kd, r, r2, scale, tmp;
    if (abstop - 0x3c9 >= 0x408 - 0x3c9) {   /* |x| < 2^-54 or |x| >= 512 */
        if (abstop - 0x3c9 >= 0x80000000) return sign_bias ? -(1.0 + x) : 1.0 + x;
        if (abstop >= 0x409) {   /* |x| >= 1024 */
            double v = hm_bits(x) >> 63 ? 0.0 : HM_INF;
            return sign_bias ? -v : v;
        }
        abstop = 0;   /* a large x: hm_exp_special below */
    }
    /* x = ln2/128*k + r, |r| <= ln2/256 */
    kd = 0x1.71547652b82fep0 * 128 * x + 0x1.8p52;
    ki = hm_bits(kd);
    kd -= 0x1.8p52;
    r = x + kd * -0x1.62e42fefa0000p-8 + kd * -0x1.cf79abc9e3b3ap-47;
    r += xtail;
    idx = 2 * (ki % 128);
    sbits = hm_exp_tab[idx + 1] + ((ki + sign_bias) << 45);
    r2 = r * r;
    tmp = hm_dbl(hm_exp_tab[idx]) + r + r2 * (C2 + r * C3) + r2 * r2 * (C4 + r * C5);
    if (abstop == 0) return hm_exp_special(tmp, sbits, ki);
    scale = hm_dbl(sbits);
    return scale + scale * tmp;
}

static double hua_m_exp(double x) {
    if ((hm_top12(x) & 0x7ff) == 0x7ff) return x != x ? x : (x > 0 ? x : 0.0);
    return hm_exp_inline(x, 0.0, 0);
}

/* The bits of x for hm_log_inline, or 0 with *special = the result when x is zero, negative, infinite or not a number. */
static inline uint64_t hm_log_arg(double x, double* special) {
    uint64_t ix = hm_bits(x);
    if (ix - 0x0010000000000000ULL < 0x7ff0000000000000ULL - 0x0010000000000000ULL) return ix;
    if (ix << 1 == 0) { *special = -HM_INF; return 0; }
    if (x != x || ix == 0x7ff0000000000000ULL) { *special = x; return 0; }
    if (ix >> 63) { *special = HM_NAN; return 0; }
    return hm_bits(x * 0x1p52) - (52ULL << 52);   /* subnormal */
}

static double hua_m_log(double x) {
    double tail, special = 0.0;
    uint64_t ix = hm_log_arg(x, &special);
    return ix ? hm_log_inline(ix, &tail) : special;
}

/* log(x) * c, with c = chi + clo and chi of 27 bits: the first product is exact, so a power of the base gives a whole number */
static inline double hm_log_scaled(double x, double chi, double clo, double c) {
    double tail, special = 0.0, y, yhi;
    uint64_t ix = hm_log_arg(x, &special);
    if (!ix) return special;
    y = hm_log_inline(ix, &tail);
    yhi = hm_dbl(hm_bits(y) & 0xfffffffff8000000ULL);
    return yhi * chi + (yhi * clo + (y - yhi + tail) * c);
}
static double hua_m_log2(double x) { return hm_log_scaled(x, 0x1.7154764000000p+0, 0x1.2b82fe1777d10p-28, 0x1.71547652b82fep+0); }
static double hua_m_log10(double x) { return hm_log_scaled(x, 0x1.bcb7b14000000p-2, 0x1.26e50e32a6ab7p-30, 0x1.bcb7b1526e50ep-2); }

/* 0: not a whole number, 1: odd, 2: even; iy is the bits of a finite non-zero value */
static inline int hm_checkint(uint64_t iy) {
    int e = (int)(iy >> 52 & 0x7ff);
    if (e < 0x3ff) return 0;
    if (e > 0x3ff + 52) return 2;
    if (iy & ((1ULL << (0x3ff + 52 - e)) - 1)) return 0;
    return iy & (1ULL << (0x3ff + 52 - e)) ? 1 : 2;
}
static inline int hm_zeroinfnan(uint64_t i) { return 2 * i - 1 >= 2 * 0x7ff0000000000000ULL - 1; }

static double hua_m_pow(double x, double y) {
    const uint64_t one = 0x3ff0000000000000ULL, inf = 0x7ff0000000000000ULL;
    uint32_t sign_bias = 0, topx = hm_top12(x), topy = hm_top12(y);
    uint64_t ix = hm_bits(x), iy = hm_bits(y);
    double lo, hi, ehi, elo, yhi, ylo, lhi, llo;
    if (topx - 0x001 >= 0x7ff - 0x001 || (topy & 0x7ff) - 0x3be >= 0x43e - 0x3be) {
        /* x is subnormal, zero, negative, inf or nan, or |y| < 2^-65 or |y| >= 2^63 */
        if (hm_zeroinfnan(iy)) {
            if (2 * iy == 0 || ix == one) return 1.0;
            if (2 * ix > 2 * inf || 2 * iy > 2 * inf) return x + y;
            if (2 * ix == 2 * one) return 1.0;
            if ((2 * ix < 2 * one) == !(iy >> 63)) return 0.0;   /* |x|<1 and y=inf, or |x|>1 and y=-inf */
            return y * y;
        }
        if (hm_zeroinfnan(ix)) {
            double x2 = x * x;
            if (ix >> 63 && hm_checkint(iy) == 1) x2 = -x2;
            if (!(iy >> 63)) return x2;
            return x2 == 0.0 ? (hm_bits(x2) >> 63 ? -HM_INF : HM_INF) : 1 / x2;
        }
        if (ix >> 63) {   /* finite x < 0 */
            int yint = hm_checkint(iy);
            if (yint == 0) return HM_NAN;
            if (yint == 1) sign_bias = HM_SIGN_BIAS;
            ix &= 0x7fffffffffffffffULL;
            topx &= 0x7ff;
        }
        if ((topy & 0x7ff) - 0x3be >= 0x43e - 0x3be) {   /* y is not odd here, so sign_bias is 0 */
            if (ix == one) return 1.0;
            if ((topy & 0x7ff) < 0x3be) return ix > one ? 1.0 + y : 1.0 - y;
            return (ix > one) == (topy < 0x800) ? HM_INF : 0.0;
        }
        if (topx == 0) ix = (hm_bits(x * 0x1p52) & 0x7fffffffffffffffULL) - (52ULL << 52);   /* subnormal x */
    }
    hi = hm_log_inline(ix, &lo);
    yhi = hm_dbl(iy & 0xfffffffff8000000ULL);
    ylo = y - yhi;
    lhi = hm_dbl(hm_bits(hi) & 0xfffffffff8000000ULL);
    llo = hi - lhi + lo;
    ehi = yhi * lhi;
    elo = ylo * lhi + y * llo;   /* |elo| < |ehi| * 2^-25 */
    return hm_exp_inline(ehi, elo, sign_bias);
}

/* ---- sin, cos, tan (musl __rem_pio2_large.c, __rem_pio2.c, __sin.c, __cos.c, __tan.c) ---- */

/* 2/pi in 24-bit pieces, enough for the largest double */
static const int32_t hm_ipio2[66] = {
    0xA2F983, 0x6E4E44, 0x1529FC, 0x2757D1, 0xF534DD, 0xC0DB62, 0x95993C, 0x439041, 0xFE5163, 0xABDEBB, 0xC561B7,
    0x246E3A, 0x424DD2, 0xE00649, 0x2EEA09, 0xD1921C, 0xFE1DEB, 0x1CB129, 0xA73EE8, 0x8235F5, 0x2EBB44, 0x84E99C,
    0x7026B4, 0x5F7E41, 0x3991D6, 0x398353, 0x39F49C, 0x845F8B, 0xBDF928, 0x3B1FF8, 0x97FFDE, 0x05980F, 0xEF2F11,
    0x8B5A0A, 0x6D1F6D, 0x367ECF, 0x27CB09, 0xB74F46, 0x3F669E, 0x5FEA2D, 0x7527BA, 0xC7EBE5, 0xF17B3D, 0x0739F7,
    0x8A5292, 0xEA6BFB, 0x5FB11F, 0x8D5D08, 0x560330, 0x46FC7B, 0x6BABF0, 0xCFBC20, 0x9AF436, 0x1DA9E3, 0x91615E,
    0xE61B08, 0x659985, 0x5F14A0, 0x68408D, 0xFFD880, 0x4D7327, 0x310606, 0x1556CA, 0x73A8C9, 0x60E27B, 0xC08C6B,
};
/* pi/2 in 24-bit pieces */
static const double hm_pio2[8] = {
    1.57079625129699707031e+00, 7.54978941586159635335e-08, 5.39030252995776476554e-15, 3.28200341580791294123e-22,
    1.27065575308067607349e-29, 1.22933308981111328932e-36, 2.73370053816464559624e-44, 2.16741683877804819444e-51,
};

/* x[0..nx-1] are 24-bit pieces of a positive number, e0 the exponent of x[0]. y[0]+y[1] = the number - n*pi/2; returns n & 7.
   Only the pieces of 2/pi that matter are multiplied, so the work does not grow with the exponent. */
static int hm_rem_pio2_large(const double* x, double* y, int e0, int nx) {
    enum { jk = 4 };   /* jk+1 = first number of pieces of 2/pi for 53-bit precision */
    int32_t jz, jx = nx - 1, jv = (e0 - 3) / 24, carry, n, iq[20], i, j, k, m = jx + jk, q0, ih;
    double z, fw, f[20], fq[20], q[20];
    if (jv < 0) jv = 0;
    q0 = e0 - 24 * (jv + 1);
    for (i = 0, j = jv - jx; i <= m; i++, j++) f[i] = j < 0 ? 0.0 : (double)hm_ipio2[j];
    for (i = 0; i <= jk; i++) {
        for (j = 0, fw = 0.0; j <= jx; j++) fw += x[j] * f[jx + i - j];
        q[i] = fw;
    }
    jz = jk;
    for (;;) {
        for (i = 0, j = jz, z = q[jz]; j > 0; i++, j--) {   /* q[] into 24-bit pieces iq[], reversed */
            fw = (double)(int32_t)(0x1p-24 * z);
            iq[i] = (int32_t)(z - 0x1p24 * fw);
            z = q[j - 1] + fw;
        }
        z = z * hm_pow2(q0);
        z -= 8.0 * floor(z * 0.125);
        n = (int32_t)z;
        z -= (double)n;
        ih = 0;   /* > 0: the fraction is at least one half */
        if (q0 > 0) {
            i = iq[jz - 1] >> (24 - q0);
            n += i;
            iq[jz - 1] -= i << (24 - q0);
            ih = iq[jz - 1] >> (23 - q0);
        } else if (q0 == 0) ih = iq[jz - 1] >> 23;
        else if (z >= 0.5) ih = 2;
        if (ih > 0) {   /* 1 - q */
            n += 1;
            carry = 0;
            for (i = 0; i < jz; i++) {
                j = iq[i];
                if (carry == 0) {
                    if (j != 0) { carry = 1; iq[i] = 0x1000000 - j; }
                } else iq[i] = 0xffffff - j;
            }
            if (q0 == 1) iq[jz - 1] &= 0x7fffff;
            else if (q0 == 2) iq[jz - 1] &= 0x3fffff;
            if (ih == 2) {
                z = 1.0 - z;
                if (carry != 0) z -= hm_pow2(q0);
            }
        }
        if (z != 0.0) break;
        j = 0;
        for (i = jz - 1; i >= jk; i--) j |= iq[i];
        if (j != 0) break;
        for (k = 1; iq[jk - k] == 0; k++) { }   /* everything cancelled: take k more pieces of 2/pi and start over */
        for (i = jz + 1; i <= jz + k; i++) {
            f[jx + i] = (double)hm_ipio2[jv + i];
            for (j = 0, fw = 0.0; j <= jx; j++) fw += x[j] * f[jx + i - j];
            q[i] = fw;
        }
        jz += k;
    }
    if (z == 0.0) {   /* drop zero terms */
        jz -= 1;
        q0 -= 24;
        while (iq[jz] == 0) { jz--; q0 -= 24; }
    } else {
        z = z * hm_pow2(-q0);
        if (z >= 0x1p24) {
            fw = (double)(int32_t)(0x1p-24 * z);
            iq[jz] = (int32_t)(z - 0x1p24 * fw);
            jz += 1;
            q0 += 24;
            iq[jz] = (int32_t)fw;
        } else iq[jz] = (int32_t)z;
    }
    fw = hm_pow2(q0);
    for (i = jz; i >= 0; i--) { q[i] = fw * (double)iq[i]; fw *= 0x1p-24; }
    for (i = jz; i >= 0; i--) {
        for (fw = 0.0, k = 0; k <= jk && k <= jz - i; k++) fw += hm_pio2[k] * q[i + k];
        fq[jz - i] = fw;
    }
    fw = 0.0;
    for (i = jz; i >= 0; i--) fw += fq[i];
    y[0] = ih == 0 ? fw : -fw;
    fw = fq[0] - fw;
    for (i = 1; i <= jz; i++) fw += fq[i];
    y[1] = ih == 0 ? fw : -fw;
    return n & 7;
}

/* y[0]+y[1] = x - n*pi/2, |y| <= pi/4 or so; returns n (only its last bits matter). x is finite, |x| > pi/4. */
static int hm_rem_pio2(double x, double* y) {
    const double toint = 0x1.8p52, pio4 = 0x1.921fb54442d18p-1, invpio2 = 6.36619772367581382433e-01,
                 pio2_1 = 1.57079632673412561417e+00, pio2_1t = 6.07710050650619224932e-11,   /* first 33 bits of pi/2, and the rest */
                 pio2_2 = 6.07710050630396597660e-11, pio2_2t = 2.02226624879595063154e-21,
                 pio2_3 = 2.02226624871116645580e-21, pio2_3t = 8.47842766036889956997e-32;
    uint64_t u = hm_bits(x);
    uint32_t ix = (uint32_t)(u >> 32) & 0x7fffffff;
    int sign = (int)(u >> 63), n, ex, ey, i;
    double z, w, t, r, fn, tx[3], ty[2];
    if (ix <= 0x401c463b && (ix & 0xfffff) != 0x921fb && ix != 0x4012d97c) {   /* |x| <= 9pi/4 and not close to a multiple of pi/2 */
        n = ix <= 0x4002d97c ? 1 : ix <= 0x400f6a7a ? 2 : ix <= 0x4015fdbc ? 3 : 4;
        fn = sign ? -(double)n : (double)n;
        z = x - fn * pio2_1;
        y[0] = z - fn * pio2_1t;
        y[1] = (z - y[0]) - fn * pio2_1t;
        return sign ? -n : n;
    }
    if (ix < 0x413921fb) {   /* |x| < 2^20*(pi/2) */
        fn = x * invpio2 + toint - toint;
        n = (int32_t)fn;
        r = x - fn * pio2_1;
        w = fn * pio2_1t;
        if (r - w < -pio4) { n--; fn--; r = x - fn * pio2_1; w = fn * pio2_1t; }
        else if (r - w > pio4) { n++; fn++; r = x - fn * pio2_1; w = fn * pio2_1t; }
        y[0] = r - w;
        ey = (int)(hm_bits(y[0]) >> 52 & 0x7ff);
        ex = (int)(ix >> 20);
        if (ex - ey > 16) {   /* second round, good to 118 bits */
            t = r;
            w = fn * pio2_2;
            r = t - w;
            w = fn * pio2_2t - ((t - r) - w);
            y[0] = r - w;
            ey = (int)(hm_bits(y[0]) >> 52 & 0x7ff);
            if (ex - ey > 49) {   /* third round, good to 151 bits: covers every case */
                t = r;
                w = fn * pio2_3;
                r = t - w;
                w = fn * pio2_3t - ((t - r) - w);
                y[0] = r - w;
            }
        }
        y[1] = (r - y[0]) - w;
        return n;
    }
    z = hm_dbl((u & 0x000fffffffffffffULL) | (uint64_t)(0x3ff + 23) << 52);   /* |x| scaled to [2^23, 2^24) */
    for (i = 0; i < 2; i++) { tx[i] = (double)(int32_t)z; z = (z - tx[i]) * 0x1p24; }
    tx[i] = z;
    while (tx[i] == 0.0) i--;
    n = hm_rem_pio2_large(tx, ty, (int)(ix >> 20) - (0x3ff + 23), i + 1);
    y[0] = sign ? -ty[0] : ty[0];
    y[1] = sign ? -ty[1] : ty[1];
    return sign ? -n : n;
}

/* sin(x+y), |x| <= pi/4, y the tail of x (tail 0: there is none) */
static inline double hm_ksin(double x, double y, int tail) {
    const double S1 = -1.66666666666666324348e-01, S2 = 8.33333333332248946124e-03, S3 = -1.98412698298579493134e-04,
                 S4 = 2.75573137070700676789e-06, S5 = -2.50507602534068634195e-08, S6 = 1.58969099521155010221e-10;
    double z = x * x, w = z * z, r = S2 + z * (S3 + z * S4) + z * w * (S5 + z * S6), v = z * x;
    return tail ? x - ((z * (0.5 * y - v * r) - y) - v * S1) : x + v * (S1 + z * r);
}
static inline double hm_kcos(double x, double y) {
    const double C1 = 4.16666666666666019037e-02, C2 = -1.38888888888741095749e-03, C3 = 2.48015872894767294178e-05,
                 C4 = -2.75573143513906633035e-07, C5 = 2.08757232129817482790e-09, C6 = -1.13596475577881948265e-11;
    double z = x * x, w = z * z, r = z * (C1 + z * (C2 + z * C3)) + w * w * (C4 + z * (C5 + z * C6)), hz = 0.5 * z;
    w = 1.0 - hz;
    return w + (((1.0 - w) - hz) + (z * r - x * y));
}
/* tan(x+y), or -1/tan(x+y) when odd is 1 */
static double hm_ktan(double x, double y, int odd) {
    static const double T[] = {
        3.33333333333334091986e-01, 1.33333333333201242699e-01, 5.39682539762260521377e-02, 2.18694882948595424599e-02,
        8.86323982359930005737e-03, 3.59207910759131235356e-03, 1.45620945432529025516e-03, 5.88041240820264096874e-04,
        2.46463134818469906812e-04, 7.81794442939557092300e-05, 7.14072491382608190305e-05, -1.85586374855275456654e-05,
        2.59073051863633712884e-05,
    };
    const double pio4 = 7.85398163397448278999e-01, pio4lo = 3.06161699786838301793e-17;
    double z, r, v, w, s, a, w0, a0;
    uint32_t hx = hm_high(x);
    int big = (hx & 0x7fffffff) >= 0x3FE59428, sign = (int)(hx >> 31);   /* |x| >= 0.6744 */
    if (big) {
        if (sign) { x = -x; y = -y; }
        x = (pio4 - x) + (pio4lo - y);
        y = 0.0;
    }
    z = x * x;
    w = z * z;
    r = T[1] + w * (T[3] + w * (T[5] + w * (T[7] + w * (T[9] + w * T[11]))));
    v = z * (T[2] + w * (T[4] + w * (T[6] + w * (T[8] + w * (T[10] + w * T[12])))));
    s = z * x;
    r = y + z * (s * (r + v) + y) + s * T[0];
    w = x + r;
    if (big) {
        s = 1 - 2 * odd;
        v = s - 2.0 * (x + (r - w * w / (w + s)));
        return sign ? -v : v;
    }
    if (!odd) return w;
    w0 = hm_cut32(w);   /* -1/(x+r) alone would be off by up to 2 units */
    v = r - (w0 - x);
    a = -1.0 / w;
    a0 = hm_cut32(a);
    return a0 + a * (1.0 + a0 * w0 + a0 * v);
}

static double hua_m_sin(double x) {
    uint32_t ix = hm_high(x) & 0x7fffffff;
    double y[2];
    if (ix <= 0x3fe921fb) return ix < 0x3e500000 ? x : hm_ksin(x, 0.0, 0);   /* |x| < 2^-26: x */
    if (ix >= 0x7ff00000) return x - x;
    switch (hm_rem_pio2(x, y) & 3) {
        case 0: return hm_ksin(y[0], y[1], 1);
        case 1: return hm_kcos(y[0], y[1]);
        case 2: return -hm_ksin(y[0], y[1], 1);
        default: return -hm_kcos(y[0], y[1]);
    }
}
static double hua_m_cos(double x) {
    uint32_t ix = hm_high(x) & 0x7fffffff;
    double y[2];
    if (ix <= 0x3fe921fb) return ix < 0x3e46a09e ? 1.0 : hm_kcos(x, 0.0);
    if (ix >= 0x7ff00000) return x - x;
    switch (hm_rem_pio2(x, y) & 3) {
        case 0: return hm_kcos(y[0], y[1]);
        case 1: return -hm_ksin(y[0], y[1], 1);
        case 2: return -hm_kcos(y[0], y[1]);
        default: return hm_ksin(y[0], y[1], 1);
    }
}
static double hua_m_tan(double x) {
    uint32_t ix = hm_high(x) & 0x7fffffff;
    double y[2];
    int n;
    if (ix <= 0x3fe921fb) return ix < 0x3e400000 ? x : hm_ktan(x, 0.0, 0);
    if (ix >= 0x7ff00000) return x - x;
    n = hm_rem_pio2(x, y);
    return hm_ktan(y[0], y[1], n & 1);
}

/* ---- asin, acos, atan, atan2 (musl asin.c, acos.c, atan.c, atan2.c, by way of Zig's std/math) ---- */

#define HM_PIO2_HI 1.57079632679489655800e+00
#define HM_PIO2_LO 6.12323399573676603587e-17
/* (asin(x) - x) / x for z = x*x, |x| <= 0.5 */
static inline double hm_asin_r(double z) {
    double p = z * (1.66666666666666657415e-01 + z * (-3.25565818622400915405e-01 + z * (2.01212532134862925881e-01 +
               z * (-4.00555345006794114027e-02 + z * (7.91534994289814532176e-04 + z * 3.47933107596021167570e-05)))));
    double q = 1.0 + z * (-2.40339491173441421878e+00 + z * (2.02094576023350569471e+00 +
               z * (-6.88283971605453293030e-01 + z * 7.70381505559019352791e-02)));
    return p / q;
}
static double hua_m_asin(double x) {
    uint32_t hx = hm_high(x), ix = hx & 0x7fffffff;
    double z, s, r, f, c, v;
    if (ix >= 0x3ff00000) {   /* |x| >= 1 or nan */
        if (x == 1.0 || x == -1.0) return x * HM_PIO2_HI;
        return HM_NAN;
    }
    if (ix < 0x3fe00000) return ix < 0x3e500000 ? x : x + x * hm_asin_r(x * x);
    z = (1.0 - fabs(x)) * 0.5;
    s = sqrt(z);
    r = hm_asin_r(z);
    if (ix >= 0x3fef3333) v = HM_PIO2_HI - (2 * (s + s * r) - HM_PIO2_LO);   /* |x| > 0.975 */
    else {
        f = hm_cut32(s);   /* f + c = sqrt(z) */
        c = (z - f * f) / (s + f);
        v = 0.5 * HM_PIO2_HI - (2 * s * r - (HM_PIO2_LO - 2 * c) - (0.5 * HM_PIO2_HI - 2 * f));
    }
    return hx >> 31 ? -v : v;
}
static double hua_m_acos(double x) {
    uint32_t hx = hm_high(x), ix = hx & 0x7fffffff;
    double z, s, w, df, c;
    if (ix >= 0x3ff00000) {
        if (x == 1.0) return 0.0;
        if (x == -1.0) return 2 * HM_PIO2_HI;
        return HM_NAN;
    }
    if (ix < 0x3fe00000) return ix <= 0x3c600000 ? HM_PIO2_HI : HM_PIO2_HI - (x - (HM_PIO2_LO - x * hm_asin_r(x * x)));
    if (hx >> 31) {   /* x <= -0.5 */
        z = (1.0 + x) * 0.5;
        s = sqrt(z);
        w = hm_asin_r(z) * s - HM_PIO2_LO;
        return 2 * (HM_PIO2_HI - (s + w));
    }
    z = (1.0 - x) * 0.5;
    s = sqrt(z);
    df = hm_cut32(s);
    c = (z - df * df) / (s + df);
    w = hm_asin_r(z) * s + c;
    return 2 * (df + w);
}
static double hua_m_atan(double x) {
    static const double hi[] = {4.63647609000806093515e-01, 7.85398163397448278999e-01, 9.82793723247329054082e-01, 1.57079632679489655800e+00};
    static const double lo[] = {2.26987774529616870924e-17, 3.06161699786838301793e-17, 1.39033110312309984516e-17, 6.12323399573676603587e-17};   /* atan of 0.5, 1, 1.5, inf */
    static const double A[] = {
        3.33333333333329318027e-01, -1.99999999998764832476e-01, 1.42857142725034663711e-01, -1.11111104054623557880e-01,
        9.09088713343650656196e-02, -7.69187620504482999495e-02, 6.66107313738753120669e-02, -5.83357013379057348645e-02,
        4.97687799461593236017e-02, -3.65315727442169155270e-02, 1.62858201153657823623e-02,
    };
    uint32_t hx = hm_high(x), ix = hx & 0x7fffffff;
    int id = -1;
    double z, w, s1, s2;
    if (ix >= 0x44100000) return x != x ? x : (hx >> 31 ? -HM_PIO2_HI : HM_PIO2_HI);   /* |x| >= 2^66 */
    if (ix < 0x3fdc0000) {   /* |x| < 0.4375 */
        if (ix < 0x3e400000) return x;
    } else {
        x = fabs(x);
        if (ix < 0x3fe60000) { id = 0; x = (2.0 * x - 1.0) / (2.0 + x); }
        else if (ix < 0x3ff30000) { id = 1; x = (x - 1.0) / (x + 1.0); }
        else if (ix < 0x40038000) { id = 2; x = (x - 1.5) / (1.0 + 1.5 * x); }
        else { id = 3; x = -1.0 / x; }
    }
    z = x * x;
    w = z * z;
    s1 = z * (A[0] + w * (A[2] + w * (A[4] + w * (A[6] + w * (A[8] + w * A[10])))));
    s2 = w * (A[1] + w * (A[3] + w * (A[5] + w * (A[7] + w * A[9]))));
    if (id < 0) return x - x * (s1 + s2);
    z = hi[id] - (x * (s1 + s2) - lo[id] - x);
    return hx >> 31 ? -z : z;
}
static double hua_m_atan2(double y, double x) {
    const double pi = 3.1415926535897931160E+00, pi_lo = 1.2246467991473531772E-16;
    uint32_t ix = hm_high(x), iy = hm_high(y);
    int m = (int)((iy >> 31 & 1) | (ix >> 30 & 2));   /* 2*sign(x) + sign(y) */
    double z;
    if (x != x || y != y) return x + y;
    if (x == 1.0) return hua_m_atan(y);
    ix &= 0x7fffffff;
    iy &= 0x7fffffff;
    if (y == 0.0) return m < 2 ? y : (m == 2 ? pi : -pi);
    if (x == 0.0) return m & 1 ? -pi / 2 : pi / 2;
    if (ix == 0x7ff00000) {
        if (iy == 0x7ff00000) z = m < 2 ? pi / 4 : 3 * pi / 4;
        else z = m < 2 ? 0.0 : pi;
        return m & 1 ? -z : z;
    }
    if (ix + (64u << 20) < iy || iy == 0x7ff00000) return m & 1 ? -pi / 2 : pi / 2;   /* |y/x| > 2^64 */
    if ((m & 2) && iy + (64u << 20) < ix) z = 0.0;   /* |y/x| < 2^-64, x < 0 */
    else z = hua_m_atan(fabs(y / x));
    switch (m) {
        case 0: return z;
        case 1: return -z;
        case 2: return pi - (z - pi_lo);
        default: return (z - pi_lo) - pi;
    }
}

#endif
