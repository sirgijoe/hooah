/* hua_math.h: exp, log, log2, log10, pow, sin, cos, tan, asin, acos, atan, atan2 for the runtime (included by hua_rt.c only).

   Why: every system's math library rounds the last digit its own way, so the same program printed different numbers on Windows,
   Linux and macOS. These functions use only operations that IEEE 754 fixes to the last bit (+ - * / sqrt floor and integer work),
   so every compiler gives the same bits, as long as it may not fuse a*b+c into one step: hua_rt.h turns that off, and the launchers
   pass -ffp-contract=off. No function here may use fma, long double or a function of the system library other than sqrt/floor/fabs.
   compiler/tests/math_bits holds the exact results; a change of any last digit is a change of the language.

   Origin (full licence texts: NOTICE in the repository root):
   - pow and its tables, asin, acos: musl libc 1.2 (src/math), MIT, Copyright (c) 2005-2020 Rich Felker, et al.
       pow and tables: Copyright (c) 2018, Arm Limited. SPDX-License-Identifier: MIT
       asin, acos:     FreeBSD msun, with the notice below; by way of the Zig standard library's port, MIT, Copyright (c) Zig contributors
   - exp, log, log2, log10: written for Hooah on pow's tables; pow without exception flags, signalling NaNs and the fma branches
   - sin, cos, tan, atan, atan2, their tables and the reduction of large angles: written for Hooah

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
#if defined(_MSC_VER)
#include <intrin.h>
#endif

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

/* the same steps as hm_exp_inline without a tail, so the same result */
#if defined(_MSC_VER) && !defined(__clang__)
#define HM_INLINE __forceinline
#else
#define HM_INLINE inline __attribute__((always_inline))
#endif
static double hua_m_exp(double x) {
    const double C2 = 0x1.ffffffffffdbdp-2, C3 = 0x1.555555555543cp-3, C4 = 0x1.55555cf172b91p-5, C5 = 0x1.1111167a4d017p-7;
    uint32_t abstop = hm_top12(x) & 0x7ff;
    uint64_t ki, sbits;
    const uint64_t* t;
    double kd, r, r2, scale, tmp;
    int large = 0;
    if (abstop - 0x3c9 >= 0x408 - 0x3c9) {   /* |x| < 2^-54 or |x| >= 512 */
        if (abstop < 0x3c9) return 1.0 + x;
        if (abstop == 0x7ff && x != x) return x;
        if (abstop >= 0x409) return hm_bits(x) >> 63 ? 0.0 : HM_INF;
        large = 1;
    }
    kd = 0x1.71547652b82fep0 * 128 * x + 0x1.8p52;
    ki = hm_bits(kd);
    kd -= 0x1.8p52;
    r = x + kd * -0x1.62e42fefa0000p-8 + kd * -0x1.cf79abc9e3b3ap-47;
    t = &hm_exp_tab[2 * (ki % 128)];
    sbits = t[1] + (ki << 45);
    r2 = r * r;
    tmp = hm_dbl(t[0]) + r + r2 * (C2 + r * C3) + r2 * r2 * (C4 + r * C5);
    if (large) return hm_exp_special(tmp, sbits, ki);
    scale = hm_dbl(sbits);
    return scale + scale * tmp;
}

/* log2(c), log10(c) for the c of hm_log_tab, each as a value rounded to 2^-42 or 2^-43 and the rest */
static const struct { double l2, l2tail, l10, l10tail; } hm_logb_tab[128] = {
    {-0x1.ffd799a84p-2, 0x1.9518ce032f41dp-48, -0x1.3428e25401p-3, 0x1.a4b127307ee7bp-45},
    {-0x1.f7a8568cbp-2, -0x1.b3b3864c60011p-44, -0x1.2f3b691c5ap-3, -0x1.7c697e103ceaap-56},
    {-0x1.ef6d67328ep-2, -0x1.103e8f00d41c8p-45, -0x1.2a46e8ca7cp-3, 0x1.759aa8c8a1f1cp-45},
    {-0x1.e726aa1e75p-2, -0x1.3483146784bd2p-44, -0x1.254b4d35e8p-3, 0x1.61f143538008cp-46},
    {-0x1.ded3fd4423p-2, -0x1.9313aec658458p-44, -0x1.204881dee8p-3, -0x1.ddd54b04da9d8p-45},
    {-0x1.d6753e032fp-2, 0x1.7c407050799bfp-44, -0x1.1b3e71ec95p-3, 0x1.0a888999b6bep-48},
    {-0x1.ce0a4923a6p-2, 0x1.e0cda8bd74461p-44, -0x1.162d082acap-3, 0x1.7838c72e86b79p-46},
    {-0x1.c592fad296p-2, 0x1.2a606046ad444p-44, -0x1.11142f0811p-3, -0x1.ab7239d8727bbp-46},
    {-0x1.bd0f2e9e79p-2, -0x1.855a216719009p-49, -0x1.0bf3d0937cp-3, -0x1.070f0bd0341b7p-45},
    {-0x1.b47ebf7388p-2, -0x1.50520a377c7ecp-45, -0x1.06cbd67a6cp-3, -0x1.db2a2c6287ecp-46},
    {-0x1.abe18797f2p-2, 0x1.6e3cb71b554e7p-47, -0x1.019c2a064bp-3, -0x1.219c5e9d9a0e2p-45},
    {-0x1.abe18797f2p-2, 0x1.6e3cb71b554e7p-47, -0x1.019c2a064bp-3, -0x1.219c5e9d9a0e2p-45},
    {-0x1.a33760a7f6p-2, -0x1.4275f1035e5e8p-48, -0x1.f8c9683468p-4, -0x1.9084e03494e7dp-48},
    {-0x1.9a802391e2p-2, -0x1.979a5db68721dp-45, -0x1.ee4aba611p-4, 0x1.bf71dec67fbefp-45},
    {-0x1.91bba891f1p-2, -0x1.c22d2cad415aep-44, -0x1.e3bc1ab0e2p-4, 0x1.8070aa756b03ep-46},
    {-0x1.88e9c72e0bp-2, -0x1.12d25b3252647p-45, -0x1.d91d5866aap-4, -0x1.33718bd9b0a89p-45},
    {-0x1.800a563162p-2, 0x1.d5e6a8a4fb059p-45, -0x1.ce6e41e464p-4, 0x1.2d85bc180e427p-47},
    {-0x1.771d2ba7fp-2, 0x1.3106e404cabb7p-44, -0x1.c3aea4a5c6p-4, -0x1.dfd3a3737ef69p-45},
    {-0x1.771d2ba7fp-2, 0x1.3106e404cabb7p-44, -0x1.c3aea4a5c6p-4, -0x1.dfd3a3737ef69p-45},
    {-0x1.6e221cd9d1p-2, 0x1.90d43956fa5d8p-45, -0x1.b8de4d3ab4p-4, 0x1.340511b402e0ap-47},
    {-0x1.6518fe4678p-2, 0x1.1646b761c48dep-44, -0x1.adfd07416cp-4, 0x1.f902891596119p-48},
    {-0x1.5c01a39fbdp-2, -0x1.a1e7e802c4828p-44, -0x1.a30a9d609ep-4, -0x1.fd38503305afcp-45},
    {-0x1.52dbdfc4c9p-2, -0x1.acdf73d83987fp-44, -0x1.9806d9414ap-4, -0x1.04b9039947bb3p-47},
    {-0x1.49a784bcd2p-2, 0x1.1d406db502403p-44, -0x1.8cf1838864p-4, -0x1.019365163f2fcp-45},
    {-0x1.49a784bcd2p-2, 0x1.1d406db502403p-44, -0x1.8cf1838864p-4, -0x1.019365163f2fcp-45},
    {-0x1.406463b1bp-2, -0x1.125d6cbcd1095p-44, -0x1.81ca63d05ap-4, -0x1.12609c6134ff5p-46},
    {-0x1.37124cea4dp-2, 0x1.0993376649b5p-45, -0x1.769140a252p-4, -0x1.bf253b3c8f51cp-46},
    {-0x1.2db10fc4dap-2, 0x1.54243b21709cep-44, -0x1.6b45df6f3ep-4, -0x1.64ac8706aa63bp-47},
    {-0x1.2db10fc4dap-2, 0x1.54243b21709cep-44, -0x1.6b45df6f3ep-4, -0x1.64ac8706aa63bp-47},
    {-0x1.24407ab0ep-2, -0x1.ce60916e52e91p-44, -0x1.5fe80488bp-4, 0x1.606adb567e739p-45},
    {-0x1.1ac05b291fp-2, -0x1.c14a31ce1b7e3p-48, -0x1.5477731974p-4, 0x1.7b786f3ec11dcp-48},
    {-0x1.11307dad31p-2, 0x1.228d3da3e961bp-44, -0x1.48f3ed1df4p-4, -0x1.1f6bc109076dp-45},
    {-0x1.11307dad31p-2, 0x1.228d3da3e961bp-44, -0x1.48f3ed1df4p-4, -0x1.1f6bc109076dp-45},
    {-0x1.0790adbb03p-2, -0x1.2de0634d33aa9p-51, -0x1.3d5d335c54p-4, 0x1.d0e6a0f629baep-45},
    {-0x1.fbc16b9026p-3, -0x1.0144751b3314fp-44, -0x1.31b3055c48p-4, 0x1.dcffc97be8c9cp-45},
    {-0x1.fbc16b9026p-3, -0x1.0144751b3314fp-44, -0x1.31b3055c48p-4, 0x1.dcffc97be8c9cp-45},
    {-0x1.e840be74e6p-3, -0x1.4998f93e7aa3cp-44, -0x1.25f5215eb6p-4, 0x1.ad88356812e52p-46},
    {-0x1.d49ee4c326p-3, 0x1.a40dc2d2a6bf7p-45, -0x1.1a23445502p-4, 0x1.fa8fcc861603fp-46},
    {-0x1.d49ee4c326p-3, 0x1.a40dc2d2a6bf7p-45, -0x1.1a23445502p-4, 0x1.fa8fcc861603fp-46},
    {-0x1.c0db6cdd94p-3, -0x1.bdc81c4db3134p-44, -0x1.0e3d29d812p-4, 0x1.3433b54d3ce1cp-45},
    {-0x1.acf5e2db4ep-3, -0x1.927dfc23d978p-44, -0x1.02428c1f08p-4, -0x1.5ea6bc2bc8c2cp-52},
    {-0x1.98edd077e8p-3, 0x1.e41fa0a62e6aep-44, -0x1.ec6647eb58p-5, -0x1.0108fa031185ap-46},
    {-0x1.98edd077e8p-3, 0x1.e41fa0a62e6aep-44, -0x1.ec6647eb58p-5, -0x1.0108fa031185ap-46},
    {-0x1.84c2bd02fp-3, -0x1.d97ee9124773bp-46, -0x1.d41d5164fcp-5, 0x1.34c5fe7714dfp-45},
    {-0x1.84c2bd02fp-3, -0x1.d97ee9124773bp-46, -0x1.d41d5164fcp-5, 0x1.34c5fe7714dfp-45},
    {-0x1.70742d4efp-3, -0x1.3f94e00e7d6bcp-46, -0x1.bba9a058ep-5, 0x1.3df2b4349e5dcp-48},
    {-0x1.5c01a39fbep-3, 0x1.2f0c0bfe9dbecp-44, -0x1.a30a9d60ap-5, 0x1.0163d7e67d282p-45},
    {-0x1.5c01a39fbep-3, 0x1.2f0c0bfe9dbecp-44, -0x1.a30a9d60ap-5, 0x1.0163d7e67d282p-45},
    {-0x1.476a9f984p-3, 0x1.1659d8e2d7d38p-44, -0x1.8a3fadeb84p-5, -0x1.fce4ebb4f9ed9p-47},
    {-0x1.32ae9e278ap-3, -0x1.c343ea3e580ebp-44, -0x1.71483427d4p-5, 0x1.56731e1eeffap-45},
    {-0x1.32ae9e278ap-3, -0x1.c343ea3e580ebp-44, -0x1.71483427d4p-5, 0x1.56731e1eeffap-45},
    {-0x1.1dcd197552p-3, -0x1.6f6bd48a860fp-44, -0x1.58238eeb34p-5, -0x1.3da7bf5153dfbp-45},
    {-0x1.1dcd197552p-3, -0x1.6f6bd48a860fp-44, -0x1.58238eeb34p-5, -0x1.3da7bf5153dfbp-45},
    {-0x1.08c588cda8p-3, 0x1.871a7610e40bdp-45, -0x1.3ed1199a6p-5, 0x1.bdafc8ad828b8p-45},
    {-0x1.e72ec117fcp-4, 0x1.a4de3424a2624p-44, -0x1.25502c0fc4p-5, 0x1.d68ffc4a50425p-46},
    {-0x1.e72ec117fcp-4, 0x1.a4de3424a2624p-44, -0x1.25502c0fc4p-5, 0x1.d68ffc4a50425p-46},
    {-0x1.bc84240adcp-4, 0x1.4459c4d3a591bp-44, -0x1.0ba01a817p-5, -0x1.5f1d45244f437p-60},
    {-0x1.bc84240adcp-4, 0x1.4459c4d3a591bp-44, -0x1.0ba01a817p-5, -0x1.5f1d45244f437p-60},
    {-0x1.918a16e464p-4, 0x1.94aa31b9b6d65p-45, -0x1.e3806acbdp-6, -0x1.63c35e7d67688p-48},
    {-0x1.663f6fac9p-4, -0x1.3167ccc538261p-44, -0x1.af5f92b01p-6, 0x1.9f05921f59258p-46},
    {-0x1.663f6fac9p-4, -0x1.3167ccc538261p-44, -0x1.af5f92b01p-6, 0x1.9f05921f59258p-46},
    {-0x1.3aa2fdd28p-4, 0x1.c7a4ff65ddbc9p-45, -0x1.7adc3df3bp-6, -0x1.ff81b980714c6p-46},
    {-0x1.3aa2fdd28p-4, 0x1.c7a4ff65ddbc9p-45, -0x1.7adc3df3bp-6, -0x1.ff81b980714c6p-46},
    {-0x1.0eb389fa28p-4, -0x1.f9ab3cf74babap-44, -0x1.45f4f5acb8p-6, -0x1.7c0eed3c4bd2bp-47},
    {-0x1.0eb389fa28p-4, -0x1.f9ab3cf74babap-44, -0x1.45f4f5acb8p-6, -0x1.7c0eed3c4bd2bp-47},
    {-0x1.c4dfab90a8p-5, -0x1.5af7a7c7c34f3p-44, -0x1.10a83a8448p-6, 0x1.3885ee7f550ap-46},
    {-0x1.c4dfab90a8p-5, -0x1.5af7a7c7c34f3p-44, -0x1.10a83a8448p-6, 0x1.3885ee7f550ap-46},
    {-0x1.6bad3758fp-5, 0x1.3c6764fc87b4ap-48, -0x1.b5e908eb1p-7, -0x1.bc807cba7f8dap-46},
    {-0x1.6bad3758fp-5, 0x1.3c6764fc87b4ap-48, -0x1.b5e908eb1p-7, -0x1.bc807cba7f8dap-46},
    {-0x1.11cd1d513p-5, -0x1.a0976c0a2827dp-44, -0x1.49b085144p-7, -0x1.b41e70df8592fp-46},
    {-0x1.6e79685c3p-6, 0x1.6eb3ac8ec0ef7p-45, -0x1.b9476a4fcp-8, -0x1.a21db136b482ep-45},
    {-0x1.6e79685c3p-6, 0x1.6eb3ac8ec0ef7p-45, -0x1.b9476a4fcp-8, -0x1.a21db136b482ep-45},
    {-0x1.6fe50b6fp-7, 0x1.ef5d00e390ap-44, -0x1.bafd4722p-9, -0x1.ed2665c1ba949p-45},
    {-0x1.6fe50b6fp-7, 0x1.ef5d00e390ap-44, -0x1.bafd4722p-9, -0x1.ed2665c1ba949p-45},
    {0, 0, 0, 0},
    {0, 0, 0, 0},
    {0x1.72c7ba21p-7, -0x1.19b14945cf6bap-44, 0x1.be76bd77cp-9, -0x1.6079e5269431bp-46},
    {0x1.743ee861fp-6, 0x1.aab1b2a41b09p-45, 0x1.c03a80ae6p-8, -0x1.fac7d2ae08e4fp-48},
    {0x1.184b8e4c58p-5, -0x1.507d6dc1f27efp-45, 0x1.51824c758p-7, 0x1.fabf59b5d80b8p-45},
    {0x1.77394c9d98p-5, -0x1.395510d1e3f81p-44, 0x1.c3d083778p-7, 0x1.310272fe17537p-45},
    {0x1.d6ebd1f2p-5, -0x1.401fbaaa67e3cp-45, 0x1.1b85d6045p-6, -0x1.65201646ebccdp-46},
    {0x1.1bb32a6004p-4, 0x1.49d0cc62a295ep-44, 0x1.559bd2407p-6, -0x1.e22fab794a816p-45},
    {0x1.4c560fe68cp-4, -0x1.077f1f5f0cc83p-44, 0x1.902c31d628p-6, 0x1.421bab5f034a4p-45},
    {0x1.64ce26c068p-4, -0x1.d5297837adb4bp-45, 0x1.ada2e8e3e8p-6, -0x1.5c85cc3231fcdp-45},
    {0x1.960caf9abcp-4, -0x1.06c243749114cp-45, 0x1.e8eeb09f3p-6, -0x1.26ac877784097p-47},
    {0x1.c7b528b71p-4, -0x1.c760bc9b188c4p-45, 0x1.125d0432ecp-5, -0x1.df23ed2ebe477p-45},
    {0x1.f9c95dc1dp-4, 0x1.164e932b2d51cp-44, 0x1.30838cdc3p-5, -0x1.00c12f7a1b586p-47},
    {0x1.097e38ce6p-3, 0x1.924ae921f7ecap-45, 0x1.3faf7c663p-5, 0x1.83662f181f53fp-47},
    {0x1.22dadc2ab4p-3, -0x1.6d25a5b8a19b2p-44, 0x1.5e3966b7e8p-5, 0x1.2951bb9cd2fb7p-45},
    {0x1.3c6fb650cep-3, -0x1.af5e9bb5386c2p-47, 0x1.7d070145f4p-5, 0x1.fae96a708581ep-46},
    {0x1.494f863b8ep-3, -0x1.968ab16b0d7bap-48, 0x1.8c878eeb04p-5, 0x1.0744e2ea4f128p-45},
    {0x1.633a8bf438p-3, -0x1.8f7aac147fdc1p-46, 0x1.abbcebd85p-5, -0x1.b0197d2cb982ep-48},
    {0x1.7046031c7ap-3, -0x1.ed0798d1aa217p-49, 0x1.bb7209d1e4p-5, -0x1.b1aad42a57f54p-45},
    {0x1.8a8980abfcp-3, -0x1.66cccab240e9p-46, 0x1.db11ed766cp-5, -0x1.40bcd23c3e44cp-45},
    {0x1.97c1cb13c8p-3, -0x1.3f7a55cd2af4cp-47, 0x1.eafd05035cp-5, -0x1.626d2c723bf3bp-48},
    {0x1.b2602497d6p-3, -0x1.974e6432d9ee8p-44, 0x1.0585283764p-4, 0x1.77c3e779b9fcfp-48},
    {0x1.bfc67a8p-3, -0x1.667f21fa8423fp-44, 0x1.0d966cc65p-4, 0x1.f3735158d42c3p-49},
    {0x1.dac22d3e44p-3, 0x1.d2fe4574e09b9p-47, 0x1.1dd5460c8cp-4, -0x1.d227d61f9e88dp-45},
    {0x1.e857d3d362p-3, -0x1.9308437e74325p-44, 0x1.2603072a26p-4, -0x1.f74be7c4de292p-50},
    {0x1.01d9bbcfa6p-2, 0x1.d45da26510033p-46, 0x1.367ba3aaa2p-4, -0x1.df5de49ddb16p-46},
    {0x1.08bce0d96p-2, -0x1.7204f55bbf90dp-44, 0x1.3ec6ad5408p-4, -0x1.e5e3b38ac267ap-46},
    {0x1.0fa848044bp-2, 0x1.a8843781eda15p-45, 0x1.471ba8a7dep-4, 0x1.5b873a39e56dcp-47},
    {0x1.1d982c9d52p-2, 0x1.c20d74c0211bfp-44, 0x1.57e3d47c3ap-4, 0x1.ef5f3c10990f4p-45},
    {0x1.249cd2b13dp-2, -0x1.49d97df07e357p-45, 0x1.605735ee98p-4, 0x1.7c3cf23a17d9fp-46},
    {0x1.32bfee370fp-2, -0x1.979a5db68721dp-46, 0x1.715d0ce368p-4, -0x1.41149840eaa65p-46},
    {0x1.39de8e155ap-2, -0x1.2101a9685c779p-47, 0x1.79efb57b1p-4, -0x1.ff281b9601ce6p-46},
    {0x1.4106017c3fp-2, -0x1.aeb8cb1ac05cdp-45, 0x1.828cfed29ap-4, 0x1.0a581f3edc493p-47},
    {0x1.48365e695dp-2, 0x1.e5aa8a607f6efp-44, 0x1.8b350364c6p-4, 0x1.2b9da13d5c8cbp-47},
    {0x1.56b22e6b58p-2, -0x1.c6d8d86531d56p-44, 0x1.9ca5aa172ap-4, -0x1.76b169f6b4949p-49},
    {0x1.5dfdcf1eebp-2, -0x1.f1bbd2926f164p-46, 0x1.a56e8325f6p-4, -0x1.bc8889d0fe1ap-47},
    {0x1.6552b49986p-2, 0x1.3bb5921006679p-45, 0x1.ae4285509ap-4, -0x1.5e950adf89934p-45},
    {0x1.6cb0f6865dp-2, -0x1.c57f2495fb7fap-44, 0x1.b721cd1716p-4, -0x1.03ad4133e8c4cp-45},
    {0x1.7b89f02cf3p-2, -0x1.54b383b0e8a55p-44, 0x1.c902a19e66p-4, -0x1.ddd18dedb6656p-45},
    {0x1.8304d90c12p-2, -0x1.66ae2a7ada553p-49, 0x1.d204698cb4p-4, 0x1.5e533080ecf32p-47},
    {0x1.8a8980abfcp-2, -0x1.66cccab240e9p-45, 0x1.db11ed766ap-4, 0x1.7e865b8783768p-45},
    {0x1.921800924ep-2, -0x1.62404772a151dp-45, 0x1.e42b4c16cap-4, 0x1.5e50ff38d4de9p-45},
    {0x1.99b072a96cp-2, 0x1.ac9bca36fd02ep-44, 0x1.ed50a4a26ep-4, 0x1.5f7ef576ada0cp-45},
    {0x1.a152f14298p-2, 0x1.b3d7b0e65d2cep-46, 0x1.f68216c9ccp-4, 0x1.c9a3bd0891bccp-46},
    {0x1.b0b67f4f47p-2, -0x1.fc02bc277071dp-44, 0x1.0484e4942bp-3, -0x1.6f30673aae7efp-45},
    {0x1.b877c57b1bp-2, 0x1.bfbf899cf2b3cp-48, 0x1.093025a199p-3, 0x1.dae5ed5e3f34cp-45},
    {0x1.c043859e3p-2, -0x1.2642415d47384p-45, 0x1.0de1b56357p-3, -0x1.3eea49e637bb3p-45},
    {0x1.c819dc2d46p-2, -0x1.bc76a2753b99bp-50, 0x1.1299a4fb3ep-3, 0x1.82c6326f70b35p-46},
    {0x1.cffae611adp-2, 0x1.2b628e2d05d76p-46, 0x1.175805d158p-3, 0x1.f04d633b79054p-45},
    {0x1.d7e6c0abc3p-2, 0x1.5e30f52d6ae75p-44, 0x1.1c1ce9955cp-3, 0x1.8b891b6d05a73p-48},
    {0x1.dfdd89d587p-2, -0x1.d4f639bb5cdf6p-46, 0x1.20e8624039p-3, -0x1.35ca658049a0ap-51},
    {0x1.e7df5fe539p-2, -0x1.532c412ba94dbp-44, 0x1.25ba8215afp-3, 0x1.ff081a4e81f0bp-45},
    {0x1.efec61b012p-2, -0x1.ea92d9e0e8ac2p-48, 0x1.2a935ba5f1p-3, 0x1.1e3f04f63ee01p-45},
    {0x1.f804ae8d0dp-2, -0x1.7f33943464056p-45, 0x1.2f7301cf4fp-3, -0x1.e1471e5cb397ep-45},
};

/* the logarithm (to any base) of zero, a negative number, infinity or not a number */
static double hm_log_special(double x) {
    if (x == 0.0) return -HM_INF;
    return x > 0.0 || x != x ? x : HM_NAN;
}

/* 1/c of hm_log_tab times 256: a whole number */
static const uint16_t hm_log_j[128] = {
    362, 360, 358, 356, 354, 352, 350, 348, 346, 344, 342, 342, 340, 338, 336, 334,
    332, 330, 330, 328, 326, 324, 322, 320, 320, 318, 316, 314, 314, 312, 310, 308,
    308, 306, 304, 304, 302, 300, 300, 298, 296, 294, 294, 292, 292, 290, 288, 288,
    286, 284, 284, 282, 282, 280, 278, 278, 276, 276, 274, 272, 272, 270, 270, 268,
    268, 266, 266, 264, 264, 262, 260, 260, 258, 258, 256, 256, 254, 252, 250, 248,
    246, 244, 242, 241, 239, 237, 235, 234, 232, 230, 229, 227, 226, 224, 223, 221,
    220, 218, 217, 215, 214, 213, 211, 210, 208, 207, 206, 205, 203, 202, 201, 200,
    198, 197, 196, 195, 194, 193, 191, 190, 189, 188, 187, 186, 185, 184, 183, 182,
};

/* x = 2^k z, r = z/c - 1 exactly, |r| < 0.0058: z*2^53 times 256/c in whole numbers gives it in one step, and the
   difference to 1 fits a double. near_ is log(1+r) - r, to 2^-59 of r. */
#define HM_LOG_REDUCE \
    uint64_t ix = hm_bits(x), tmp, iz; \
    double kd, r, r2, near_, t1, hi, lo; \
    int i; \
    if (ix - 0x0010000000000000ULL >= 0x7ff0000000000000ULL - 0x0010000000000000ULL) { \
        if (!(x > 0.0 && x < 1.0)) return hm_log_special(x); \
        ix = hm_bits(x * 0x1p52) - (52ULL << 52);   /* subnormal */ \
    } \
    tmp = ix - 0x3fe6955500000000ULL; \
    i = (int)((tmp >> 45) % 128); \
    kd = (double)(int)((int64_t)tmp >> 52); \
    iz = ix - (tmp & 0xfff0000000000000ULL);   /* the bits of z, 0.70 <= z < 1.42 */ \
    iz = ((iz & 0x000fffffffffffffULL) | 0x0010000000000000ULL) << (iz >> 52 & 1); \
    r = (double)((int64_t)(iz * hm_log_j[i]) - (1LL << 61)) * 0x1p-61; \
    r2 = r * r; \
    near_ = r2 * (-0.5 + r * (0x1.5555555555558p-2 + r * -0x1.fffffffe8bc0ap-3 + r2 * (0x1.999999974601p-3 + r * -0x1.5558079b3c5edp-3 + r2 * 0x1.2495296f22534p-3)))

static double hua_m_log(double x) {
    HM_LOG_REDUCE;
    t1 = kd * 0x1.62e42fefa3800p-1 + hm_log_tab[i].logc;
    hi = t1 + r;
    lo = t1 - hi + r + (kd * 0x1.ef35793c76730p-45 + hm_log_tab[i].logctail);
    return hi + (lo + near_);
}
/* log(1+r)/log(b) = rhi*chi (exact: 21 and 27 bits) + rhi*clo + (rlo + near)*c: a power of the base gives a whole number */
static double hua_m_log2(double x) {
    double rhi, rlo;
    HM_LOG_REDUCE;
    t1 = kd + hm_logb_tab[i].l2;
    rhi = hm_cut32(r);
    rlo = r - rhi;
    r = rhi * 0x1.7154764p+0;
    hi = t1 + r;
    lo = t1 - hi + r + hm_logb_tab[i].l2tail;
    return hi + (lo + (rhi * 0x1.2b82fe1777d1p-28 + (rlo + near_) * 0x1.71547652b82fep+0));
}
static double hua_m_log10(double x) {
    double rhi, rlo;
    HM_LOG_REDUCE;
    t1 = kd * 0x1.34413509f78p-2 + hm_logb_tab[i].l10;
    rhi = hm_cut32(r);
    rlo = r - rhi;
    r = rhi * 0x1.bcb7b14p-2;
    hi = t1 + r;
    lo = t1 - hi + r + (kd * 0x1.fef311f12b358p-46 + hm_logb_tab[i].l10tail);
    return hi + (lo + (rhi * 0x1.26e50e32a6ab7p-30 + (rlo + near_) * 0x1.bcb7b1526e50ep-2));
}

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

/* ---- sin, cos, tan (written for Hooah) ----
   x = n*pi/64 + r + rl, |r| <= pi/128. With S = sin(n*pi/64), C = cos(n*pi/64):
   sin(x) = S + C*r + ... where C = sigma + cm, sigma a power of two, so S + sigma*r keeps every bit and the rest is small.
   The last-digit error stays near 0.52 units. cos(x) is entry n+32. */

/* sin(n*pi/64) = s + slo; cos(n*pi/64) = sigma + cm */
static const struct { double s, slo, sigma, cm; } hm_sc_tab[128] = {
    {0, 0, 0x1p+0, 0},
    {0x1.91f65f10dd814p-5, -0x1.912bd0d569a9p-61, 0x1p+0, -0x1.3bc390d250439p-10},
    {0x1.917a6bc29b42cp-4, -0x1.e2718d26ed688p-60, 0x1p+0, -0x1.3b92e176d6d31p-8},
    {0x1.2c8106e8e613ap-3, 0x1.13000a89a11ep-58, 0x1p+0, -0x1.62aa03dd6ba58p-7},
    {0x1.8f8b83c69a60bp-3, -0x1.26d19b9ff8d82p-57, 0x1p+0, -0x1.3ad06011469fbp-6},
    {0x1.f19f97b215f1bp-3, -0x1.42deef11da2c4p-57, 0x1p+0, -0x1.eb0208db9e51bp-6},
    {0x1.294062ed59f06p-2, -0x1.5d28da2c4612dp-56, 0x1p+0, -0x1.60bea939d225ap-5},
    {0x1.58f9a75ab1fddp-2, -0x1.efdc0d58cf62p-62, 0x1p+0, -0x1.dedefb09791b4p-5},
    {0x1.87de2a6aea963p-2, -0x1.72cedd3d5a61p-57, 0x1p+0, -0x1.37ca1866b95cfp-4},
    {0x1.b5d1009e15ccp-2, 0x1.5b362cb974183p-57, 0x1p+0, -0x1.894285e19c468p-4},
    {0x1.e2b5d3806f63bp-2, 0x1.e0d891d3c6841p-58, 0x1p+0, -0x1.e3a6873fa1279p-4},
    {0x1.073879922ffeep-1, -0x1.a5a014347406cp-55, 0x1p+0, -0x1.235f2eb9a470ap-3},
    {0x1.1c73b39ae68c8p-1, 0x1.b25dd267f66p-55, 0x1p+0, -0x1.592675bc57974p-3},
    {0x1.30ff7fce17035p-1, -0x1.efcc626f74a6fp-57, 0x1p+0, -0x1.9307ee031e2fdp-3},
    {0x1.44cf325091dd6p-1, 0x1.8076a2cfdc6b3p-57, 0x1p+0, -0x1.d0dfe53aba2fdp-3},
    {0x1.57d69348cecap-1, -0x1.75720992bfbb2p-55, 0x1p-1, 0x1.ed77c89aabebbp-3},
    {0x1.6a09e667f3bcdp-1, -0x1.bdd3413b26456p-55, 0x1p-1, 0x1.a827999fcef32p-3},
    {0x1.7b5df226aafafp-1, -0x1.0f537acdf0ad7p-56, 0x1p-1, 0x1.5f5a4d233b27fp-3},
    {0x1.8bc806b151741p-1, -0x1.2c5e12ed1336dp-55, 0x1p-1, 0x1.133cc94247758p-3},
    {0x1.9b3e047f38741p-1, -0x1.30ee286712474p-55, 0x1p-1, 0x1.87fbfe70b81a7p-4},
    {0x1.a9b66290ea1a3p-1, 0x1.9f630e8b6dac8p-60, 0x1p-1, 0x1.c73b39ae68c87p-5},
    {0x1.b728345196e3ep-1, -0x1.bc69f324e6d61p-55, 0x1p-1, 0x1.ce1e648bffb66p-7},
    {0x1.c38b2f180bdb1p-1, -0x1.6e0b1757c8d07p-56, 0x1p-1, -0x1.d4a2c7f909c4ep-6},
    {0x1.ced7af43cc773p-1, -0x1.e7b6bb5ab58aep-58, 0x1p-1, -0x1.28bbfd87a8cffp-4},
    {0x1.d906bcf328d46p-1, 0x1.457e610231ac2p-56, 0x1p-1, -0x1.e087565455a75p-4},
    {0x1.e212104f686e5p-1, -0x1.014c76c126527p-55, 0x1p-2, 0x1.63e69d6ac7f74p-4},
    {0x1.e9f4156c62ddap-1, 0x1.760b1e2e3f81ep-55, 0x1p-2, 0x1.4a03176acf82dp-5},
    {0x1.f0a7efb9230d7p-1, 0x1.52c7adc6b4989p-56, 0x1p-2, -0x1.cc0d09bd41caap-8},
    {0x1.f6297cff75cbp-1, 0x1.562172a361fd3p-56, 0x1p-2, -0x1.c1d1f0e5967d5p-5},
    {0x1.fa7557f08a517p-1, -0x1.7a0a8ca13571fp-55, 0x1p-3, 0x1.64083747309d1p-6},
    {0x1.fd88da3d12526p-1, -0x1.87df6378811c7p-55, 0x1p-3, -0x1.ba1650f592f5p-6},
    {0x1.ff621e3796d7ep-1, -0x1.c57bc2e24aa15p-57, 0x1p-4, -0x1.b82683bc89fbp-7},
    {0x1p+0, 0, 0, 0},
    {0x1.ff621e3796d7ep-1, -0x1.c57bc2e24aa15p-57, -0x1p-4, 0x1.b82683bc89fbp-7},
    {0x1.fd88da3d12526p-1, -0x1.87df6378811c7p-55, -0x1p-3, 0x1.ba1650f592f5p-6},
    {0x1.fa7557f08a517p-1, -0x1.7a0a8ca13571fp-55, -0x1p-3, -0x1.64083747309d1p-6},
    {0x1.f6297cff75cbp-1, 0x1.562172a361fd3p-56, -0x1p-2, 0x1.c1d1f0e5967d5p-5},
    {0x1.f0a7efb9230d7p-1, 0x1.52c7adc6b4989p-56, -0x1p-2, 0x1.cc0d09bd41caap-8},
    {0x1.e9f4156c62ddap-1, 0x1.760b1e2e3f81ep-55, -0x1p-2, -0x1.4a03176acf82dp-5},
    {0x1.e212104f686e5p-1, -0x1.014c76c126527p-55, -0x1p-2, -0x1.63e69d6ac7f74p-4},
    {0x1.d906bcf328d46p-1, 0x1.457e610231ac2p-56, -0x1p-1, 0x1.e087565455a75p-4},
    {0x1.ced7af43cc773p-1, -0x1.e7b6bb5ab58aep-58, -0x1p-1, 0x1.28bbfd87a8cffp-4},
    {0x1.c38b2f180bdb1p-1, -0x1.6e0b1757c8d07p-56, -0x1p-1, 0x1.d4a2c7f909c4ep-6},
    {0x1.b728345196e3ep-1, -0x1.bc69f324e6d61p-55, -0x1p-1, -0x1.ce1e648bffb66p-7},
    {0x1.a9b66290ea1a3p-1, 0x1.9f630e8b6dac8p-60, -0x1p-1, -0x1.c73b39ae68c87p-5},
    {0x1.9b3e047f38741p-1, -0x1.30ee286712474p-55, -0x1p-1, -0x1.87fbfe70b81a7p-4},
    {0x1.8bc806b151741p-1, -0x1.2c5e12ed1336dp-55, -0x1p-1, -0x1.133cc94247758p-3},
    {0x1.7b5df226aafafp-1, -0x1.0f537acdf0ad7p-56, -0x1p-1, -0x1.5f5a4d233b27fp-3},
    {0x1.6a09e667f3bcdp-1, -0x1.bdd3413b26456p-55, -0x1p-1, -0x1.a827999fcef32p-3},
    {0x1.57d69348cecap-1, -0x1.75720992bfbb2p-55, -0x1p-1, -0x1.ed77c89aabebbp-3},
    {0x1.44cf325091dd6p-1, 0x1.8076a2cfdc6b3p-57, -0x1p+0, 0x1.d0dfe53aba2fdp-3},
    {0x1.30ff7fce17035p-1, -0x1.efcc626f74a6fp-57, -0x1p+0, 0x1.9307ee031e2fdp-3},
    {0x1.1c73b39ae68c8p-1, 0x1.b25dd267f66p-55, -0x1p+0, 0x1.592675bc57974p-3},
    {0x1.073879922ffeep-1, -0x1.a5a014347406cp-55, -0x1p+0, 0x1.235f2eb9a470ap-3},
    {0x1.e2b5d3806f63bp-2, 0x1.e0d891d3c6841p-58, -0x1p+0, 0x1.e3a6873fa1279p-4},
    {0x1.b5d1009e15ccp-2, 0x1.5b362cb974183p-57, -0x1p+0, 0x1.894285e19c468p-4},
    {0x1.87de2a6aea963p-2, -0x1.72cedd3d5a61p-57, -0x1p+0, 0x1.37ca1866b95cfp-4},
    {0x1.58f9a75ab1fddp-2, -0x1.efdc0d58cf62p-62, -0x1p+0, 0x1.dedefb09791b4p-5},
    {0x1.294062ed59f06p-2, -0x1.5d28da2c4612dp-56, -0x1p+0, 0x1.60bea939d225ap-5},
    {0x1.f19f97b215f1bp-3, -0x1.42deef11da2c4p-57, -0x1p+0, 0x1.eb0208db9e51bp-6},
    {0x1.8f8b83c69a60bp-3, -0x1.26d19b9ff8d82p-57, -0x1p+0, 0x1.3ad06011469fbp-6},
    {0x1.2c8106e8e613ap-3, 0x1.13000a89a11ep-58, -0x1p+0, 0x1.62aa03dd6ba58p-7},
    {0x1.917a6bc29b42cp-4, -0x1.e2718d26ed688p-60, -0x1p+0, 0x1.3b92e176d6d31p-8},
    {0x1.91f65f10dd814p-5, -0x1.912bd0d569a9p-61, -0x1p+0, 0x1.3bc390d250439p-10},
    {0, 0, -0x1p+0, 0},
    {-0x1.91f65f10dd814p-5, 0x1.912bd0d569a9p-61, -0x1p+0, 0x1.3bc390d250439p-10},
    {-0x1.917a6bc29b42cp-4, 0x1.e2718d26ed688p-60, -0x1p+0, 0x1.3b92e176d6d31p-8},
    {-0x1.2c8106e8e613ap-3, -0x1.13000a89a11ep-58, -0x1p+0, 0x1.62aa03dd6ba58p-7},
    {-0x1.8f8b83c69a60bp-3, 0x1.26d19b9ff8d82p-57, -0x1p+0, 0x1.3ad06011469fbp-6},
    {-0x1.f19f97b215f1bp-3, 0x1.42deef11da2c4p-57, -0x1p+0, 0x1.eb0208db9e51bp-6},
    {-0x1.294062ed59f06p-2, 0x1.5d28da2c4612dp-56, -0x1p+0, 0x1.60bea939d225ap-5},
    {-0x1.58f9a75ab1fddp-2, 0x1.efdc0d58cf62p-62, -0x1p+0, 0x1.dedefb09791b4p-5},
    {-0x1.87de2a6aea963p-2, 0x1.72cedd3d5a61p-57, -0x1p+0, 0x1.37ca1866b95cfp-4},
    {-0x1.b5d1009e15ccp-2, -0x1.5b362cb974183p-57, -0x1p+0, 0x1.894285e19c468p-4},
    {-0x1.e2b5d3806f63bp-2, -0x1.e0d891d3c6841p-58, -0x1p+0, 0x1.e3a6873fa1279p-4},
    {-0x1.073879922ffeep-1, 0x1.a5a014347406cp-55, -0x1p+0, 0x1.235f2eb9a470ap-3},
    {-0x1.1c73b39ae68c8p-1, -0x1.b25dd267f66p-55, -0x1p+0, 0x1.592675bc57974p-3},
    {-0x1.30ff7fce17035p-1, 0x1.efcc626f74a6fp-57, -0x1p+0, 0x1.9307ee031e2fdp-3},
    {-0x1.44cf325091dd6p-1, -0x1.8076a2cfdc6b3p-57, -0x1p+0, 0x1.d0dfe53aba2fdp-3},
    {-0x1.57d69348cecap-1, 0x1.75720992bfbb2p-55, -0x1p-1, -0x1.ed77c89aabebbp-3},
    {-0x1.6a09e667f3bcdp-1, 0x1.bdd3413b26456p-55, -0x1p-1, -0x1.a827999fcef32p-3},
    {-0x1.7b5df226aafafp-1, 0x1.0f537acdf0ad7p-56, -0x1p-1, -0x1.5f5a4d233b27fp-3},
    {-0x1.8bc806b151741p-1, 0x1.2c5e12ed1336dp-55, -0x1p-1, -0x1.133cc94247758p-3},
    {-0x1.9b3e047f38741p-1, 0x1.30ee286712474p-55, -0x1p-1, -0x1.87fbfe70b81a7p-4},
    {-0x1.a9b66290ea1a3p-1, -0x1.9f630e8b6dac8p-60, -0x1p-1, -0x1.c73b39ae68c87p-5},
    {-0x1.b728345196e3ep-1, 0x1.bc69f324e6d61p-55, -0x1p-1, -0x1.ce1e648bffb66p-7},
    {-0x1.c38b2f180bdb1p-1, 0x1.6e0b1757c8d07p-56, -0x1p-1, 0x1.d4a2c7f909c4ep-6},
    {-0x1.ced7af43cc773p-1, 0x1.e7b6bb5ab58aep-58, -0x1p-1, 0x1.28bbfd87a8cffp-4},
    {-0x1.d906bcf328d46p-1, -0x1.457e610231ac2p-56, -0x1p-1, 0x1.e087565455a75p-4},
    {-0x1.e212104f686e5p-1, 0x1.014c76c126527p-55, -0x1p-2, -0x1.63e69d6ac7f74p-4},
    {-0x1.e9f4156c62ddap-1, -0x1.760b1e2e3f81ep-55, -0x1p-2, -0x1.4a03176acf82dp-5},
    {-0x1.f0a7efb9230d7p-1, -0x1.52c7adc6b4989p-56, -0x1p-2, 0x1.cc0d09bd41caap-8},
    {-0x1.f6297cff75cbp-1, -0x1.562172a361fd3p-56, -0x1p-2, 0x1.c1d1f0e5967d5p-5},
    {-0x1.fa7557f08a517p-1, 0x1.7a0a8ca13571fp-55, -0x1p-3, -0x1.64083747309d1p-6},
    {-0x1.fd88da3d12526p-1, 0x1.87df6378811c7p-55, -0x1p-3, 0x1.ba1650f592f5p-6},
    {-0x1.ff621e3796d7ep-1, 0x1.c57bc2e24aa15p-57, -0x1p-4, 0x1.b82683bc89fbp-7},
    {-0x1p+0, 0, 0, 0},
    {-0x1.ff621e3796d7ep-1, 0x1.c57bc2e24aa15p-57, 0x1p-4, -0x1.b82683bc89fbp-7},
    {-0x1.fd88da3d12526p-1, 0x1.87df6378811c7p-55, 0x1p-3, -0x1.ba1650f592f5p-6},
    {-0x1.fa7557f08a517p-1, 0x1.7a0a8ca13571fp-55, 0x1p-3, 0x1.64083747309d1p-6},
    {-0x1.f6297cff75cbp-1, -0x1.562172a361fd3p-56, 0x1p-2, -0x1.c1d1f0e5967d5p-5},
    {-0x1.f0a7efb9230d7p-1, -0x1.52c7adc6b4989p-56, 0x1p-2, -0x1.cc0d09bd41caap-8},
    {-0x1.e9f4156c62ddap-1, -0x1.760b1e2e3f81ep-55, 0x1p-2, 0x1.4a03176acf82dp-5},
    {-0x1.e212104f686e5p-1, 0x1.014c76c126527p-55, 0x1p-2, 0x1.63e69d6ac7f74p-4},
    {-0x1.d906bcf328d46p-1, -0x1.457e610231ac2p-56, 0x1p-1, -0x1.e087565455a75p-4},
    {-0x1.ced7af43cc773p-1, 0x1.e7b6bb5ab58aep-58, 0x1p-1, -0x1.28bbfd87a8cffp-4},
    {-0x1.c38b2f180bdb1p-1, 0x1.6e0b1757c8d07p-56, 0x1p-1, -0x1.d4a2c7f909c4ep-6},
    {-0x1.b728345196e3ep-1, 0x1.bc69f324e6d61p-55, 0x1p-1, 0x1.ce1e648bffb66p-7},
    {-0x1.a9b66290ea1a3p-1, -0x1.9f630e8b6dac8p-60, 0x1p-1, 0x1.c73b39ae68c87p-5},
    {-0x1.9b3e047f38741p-1, 0x1.30ee286712474p-55, 0x1p-1, 0x1.87fbfe70b81a7p-4},
    {-0x1.8bc806b151741p-1, 0x1.2c5e12ed1336dp-55, 0x1p-1, 0x1.133cc94247758p-3},
    {-0x1.7b5df226aafafp-1, 0x1.0f537acdf0ad7p-56, 0x1p-1, 0x1.5f5a4d233b27fp-3},
    {-0x1.6a09e667f3bcdp-1, 0x1.bdd3413b26456p-55, 0x1p-1, 0x1.a827999fcef32p-3},
    {-0x1.57d69348cecap-1, 0x1.75720992bfbb2p-55, 0x1p-1, 0x1.ed77c89aabebbp-3},
    {-0x1.44cf325091dd6p-1, -0x1.8076a2cfdc6b3p-57, 0x1p+0, -0x1.d0dfe53aba2fdp-3},
    {-0x1.30ff7fce17035p-1, 0x1.efcc626f74a6fp-57, 0x1p+0, -0x1.9307ee031e2fdp-3},
    {-0x1.1c73b39ae68c8p-1, -0x1.b25dd267f66p-55, 0x1p+0, -0x1.592675bc57974p-3},
    {-0x1.073879922ffeep-1, 0x1.a5a014347406cp-55, 0x1p+0, -0x1.235f2eb9a470ap-3},
    {-0x1.e2b5d3806f63bp-2, -0x1.e0d891d3c6841p-58, 0x1p+0, -0x1.e3a6873fa1279p-4},
    {-0x1.b5d1009e15ccp-2, -0x1.5b362cb974183p-57, 0x1p+0, -0x1.894285e19c468p-4},
    {-0x1.87de2a6aea963p-2, 0x1.72cedd3d5a61p-57, 0x1p+0, -0x1.37ca1866b95cfp-4},
    {-0x1.58f9a75ab1fddp-2, 0x1.efdc0d58cf62p-62, 0x1p+0, -0x1.dedefb09791b4p-5},
    {-0x1.294062ed59f06p-2, 0x1.5d28da2c4612dp-56, 0x1p+0, -0x1.60bea939d225ap-5},
    {-0x1.f19f97b215f1bp-3, 0x1.42deef11da2c4p-57, 0x1p+0, -0x1.eb0208db9e51bp-6},
    {-0x1.8f8b83c69a60bp-3, 0x1.26d19b9ff8d82p-57, 0x1p+0, -0x1.3ad06011469fbp-6},
    {-0x1.2c8106e8e613ap-3, -0x1.13000a89a11ep-58, 0x1p+0, -0x1.62aa03dd6ba58p-7},
    {-0x1.917a6bc29b42cp-4, 0x1.e2718d26ed688p-60, 0x1p+0, -0x1.3b92e176d6d31p-8},
    {-0x1.91f65f10dd814p-5, 0x1.912bd0d569a9p-61, 0x1p+0, -0x1.3bc390d250439p-10},
};
/* 1/(2*pi) in 64-bit pieces after one zero piece, enough for the largest double */
static const uint64_t hm_inv2pi[20] = {
    0x0000000000000000ULL, 0x28be60db9391054aULL, 0x7f09d5f47d4d3770ULL, 0x36d8a5664f10e410ULL, 0x7f9458eaf7aef158ULL,
    0x6dc91b8e909374b8ULL, 0x01924bba82746487ULL, 0x3f877ac72c4a69cfULL, 0xba208d7d4baed121ULL, 0x3a671c09ad17df90ULL,
    0x4e64758e60d4ce7dULL, 0x272117e2ef7e4a0eULL, 0xc7fe25fff7816603ULL, 0xfbcbc462d6829b47ULL, 0xdb4d9fb3c9f2c26dULL,
    0xd3d18fd9a797fa8bULL, 0x5d49eeb1faf97c5eULL, 0xcf41ce7de294a4baULL, 0x9afed7ec47e35742ULL, 0x1580cc11bf1edaeaULL,
};

static inline uint64_t hm_mul64(uint64_t a, uint64_t b, uint64_t* high) {
#if defined(__SIZEOF_INT128__)
    unsigned __int128 p = (unsigned __int128)a * b;
    *high = (uint64_t)(p >> 64);
    return (uint64_t)p;
#elif defined(_MSC_VER) && defined(_M_X64)
    return _umul128(a, b, high);
#else
    uint64_t al = a & 0xffffffff, ah = a >> 32, bl = b & 0xffffffff, bh = b >> 32;
    uint64_t ll = al * bl, m1 = ah * bl + (ll >> 32), m2 = al * bh + (m1 & 0xffffffff);
    *high = ah * bh + (m1 >> 32) + (m2 >> 32);
    return a * b;
#endif
}
static inline int hm_clz64(uint64_t x) {   /* x is not 0 */
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_clzll(x);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
    unsigned long i;
    _BitScanReverse64(&i, x);
    return 63 - (int)i;
#else
    int n = 0;
    while (!(x >> 63)) { x <<= 1; n++; }
    return n;
#endif
}

/* The reduction in whole numbers: x/(2*pi) without its whole turns, as a 192-bit fraction. For |x| >= 2^-11, finite. */
static HM_INLINE int hm_reduce_big(double x, double* rh, double* rl) {
    uint64_t u = hm_bits(x), m = (u & 0x000fffffffffffffULL) | 0x0010000000000000ULL, w[3], a0, a1, a2, h1, h2, g, f0, f1, h, neg;
    int pos = (int)(u >> 52 & 0x7ff) - 1075 + 64, j = pos >> 6, s = pos & 63, i, n, lz;
    double scale;
    for (i = 0; i < 3; i++) w[i] = hm_inv2pi[j + i] << s | hm_inv2pi[j + i + 1] >> 1 >> (63 - s);
    a2 = hm_mul64(m, w[2], &h2);
    a1 = hm_mul64(m, w[1], &h1);
    a0 = m * w[0] + h1;
    a1 += h2;
    a0 += a1 < h2;
    n = (int)((a0 + (1ULL << 56)) >> 57);   /* the nearest of 128 steps */
    f1 = a0 << 7 | a1 >> 57;                /* the rest, a signed 128-bit fraction of a step */
    f0 = a1 << 7 | a2 >> 57;
    neg = 0 - (f1 >> 63);                   /* all ones when it is negative; the sign is random, so no branch on it */
    f0 = (f0 ^ neg) - neg;
    f1 = (f1 ^ neg) + (neg & (f0 == 0));
    lz = 0;
    if (f1 == 0) { f1 = f0 | 1; f0 = 0; lz = 64; }
    i = hm_clz64(f1);
    g = f1 << i | f0 >> 1 >> (63 - i);
    lz += i;
    hm_mul64(g, 0xc90fdaa22168c234ULL, &h);   /* times pi/4 * 2^64 */
    scale = hm_dbl((uint64_t)(0x3ff - 68 - lz) << 52 | ((neg ^ u) & 0x8000000000000000ULL));
    *rh = (double)(int64_t)(h >> 11) * 2048.0 * scale;
    *rl = (double)(int)(h & 0x7ff) * scale;
    return u >> 63 ? -n : n;
}
static HM_INLINE int hm_reduce(double x, uint32_t abstop, double* rh, double* rl) {
    double fn, t, w, r;
    int n;
    if (abstop >= 0x40f) {   /* |x| >= 65536 */
    big: {
            double a, b;   /* not rh and rl: only these two have to live in memory */
            n = hm_reduce_big(x, &a, &b);
            *rh = a;
            *rl = b;
            return n;
        }
    }
    fn = x * 0x1.45f306dc9c883p+4 + 0x1.8p52;
    n = (int)(uint32_t)hm_bits(fn);
    fn -= 0x1.8p52;
    t = x - fn * 0x1.921fb544p-5;   /* exact: 32 bits times 21 bits */
    w = fn * 0x1.0b4611a6p-39;
    r = t - w;
    if (fabs(r) < 0x1p-35) goto big;   /* x is next to a multiple of pi/64: more digits of pi */
    *rh = r;
    *rl = t - r - w - fn * 0x1.3198a2e037073p-74;
    return n;
}
/* sin((n*pi/64) + r + rl) = the result + *tail */
static inline double hm_sin_step(int n, double r, double rl, double z, double r3p, double cm1, double* tail) {
    const double s = hm_sc_tab[n & 127].s, sigma = hm_sc_tab[n & 127].sigma, cm = hm_sc_tab[n & 127].cm;
    double a = sigma * r, hi = s + a;
    (void)z;
    *tail = s - hi + a + (hm_sc_tab[n & 127].slo + cm * r + s * cm1 + (sigma + cm) * (rl + r3p));
    return hi;
}
#define HM_TRIG_POLY(r) \
    z = r * r; \
    r3p = r * z * (-0x1.5555555555555p-3 + z * (0x1.11111110c1e7p-7 + z * -0x1.a018ab654356p-13)); \
    cm1 = z * (-0x1.fffffffffffe8p-2 + z * (0x1.55555553c9832p-5 + z * -0x1.6c14c013d4cp-10))

static double hua_m_sin(double x) {
    uint32_t abstop = hm_top12(x) & 0x7ff;
    double r, rl, z, r3p, cm1, tail, hi;
    int n;
    if (abstop - 0x3e4 >= 0x7ff - 0x3e4) return abstop == 0x7ff ? x - x : x;   /* |x| < 2^-27: x */
    n = hm_reduce(x, abstop, &r, &rl);
    HM_TRIG_POLY(r);
    hi = hm_sin_step(n, r, rl, z, r3p, cm1, &tail);
    return hi + tail;
}
static double hua_m_cos(double x) {
    uint32_t abstop = hm_top12(x) & 0x7ff;
    double r, rl, z, r3p, cm1, tail, hi;
    int n;
    if (abstop - 0x3e4 >= 0x7ff - 0x3e4) return abstop == 0x7ff ? x - x : 1.0;
    n = hm_reduce(x, abstop, &r, &rl);
    HM_TRIG_POLY(r);
    hi = hm_sin_step(n + 32, r, rl, z, r3p, cm1, &tail);
    return hi + tail;
}
/* tan(j*pi/64) for j = -16..15 */
static const struct { double hi, lo; } hm_tan_tab[32] = {
    {-0x1p+0, 0}, {-0x1.d00cbc7384d2ep-1, -0x1.8dcad85e60fbep-56}, {-0x1.a43002ae4285p-1, 0x1.a6db80fe796fep-56}, {-0x1.7bb99ed2990cfp-1, 0x1.aa7538e44e996p-55},
    {-0x1.561b82ab7f99p-1, -0x1.7a8c52172b675p-55}, {-0x1.32e1889047ffdp-1, 0x1.10b4421e6a4f8p-55}, {-0x1.11ab7190834ecp-1, 0x1.e564bcd1e635dp-55}, {-0x1.e450e0d273e7ap-2, -0x1.41522f15e53c5p-56},
    {-0x1.a827999fcef32p-2, -0x1.08b2fb1366ea9p-56}, {-0x1.6e649f7d78649p-2, -0x1.78e945dc3913cp-57}, {-0x1.36a08355c63dcp-2, 0x1.d704d1bfdb6e8p-57}, {-0x1.007fa758626aep-2, -0x1.5a6d6c3c8b6a7p-57},
    {-0x1.975f5e0553158p-3, -0x1.ef5d367441946p-61}, {-0x1.2fcac73a6064p-3, -0x1.2cfb5a746f62cp-58}, {-0x1.936bb8c5b2da2p-4, -0x1.87d054f689d7ap-58}, {-0x1.927278a3b1162p-5, -0x1.ada13ceebab9dp-64},
    {0, 0}, {0x1.927278a3b1162p-5, 0x1.ada13ceebab9dp-64}, {0x1.936bb8c5b2da2p-4, 0x1.87d054f689d7ap-58}, {0x1.2fcac73a6064p-3, 0x1.2cfb5a746f62cp-58},
    {0x1.975f5e0553158p-3, 0x1.ef5d367441946p-61}, {0x1.007fa758626aep-2, 0x1.5a6d6c3c8b6a7p-57}, {0x1.36a08355c63dcp-2, -0x1.d704d1bfdb6e8p-57}, {0x1.6e649f7d78649p-2, 0x1.78e945dc3913cp-57},
    {0x1.a827999fcef32p-2, 0x1.08b2fb1366ea9p-56}, {0x1.e450e0d273e7ap-2, 0x1.41522f15e53c5p-56}, {0x1.11ab7190834ecp-1, -0x1.e564bcd1e635dp-55}, {0x1.32e1889047ffdp-1, -0x1.10b4421e6a4f8p-55},
    {0x1.561b82ab7f99p-1, 0x1.7a8c52172b675p-55}, {0x1.7bb99ed2990cfp-1, -0x1.aa7538e44e996p-55}, {0x1.a43002ae4285p-1, -0x1.a6db80fe796fep-56}, {0x1.d00cbc7384d2ep-1, 0x1.8dcad85e60fbep-56},
};
/* x = m*pi/2 + j*pi/64 + r. With T = tan(j*pi/64), t = tan(r): tan(x) = (T + t)/(1 - T*t) for an even m, -(1 - T*t)/(T + t) for an odd one. */
static double hua_m_tan(double x) {
    uint32_t abstop = hm_top12(x) & 0x7ff;
    double r, rl, z, t3, t, p, T, d, dlo, e, elo, inv, q, d1;
    int n;
    if (abstop - 0x3e4 >= 0x7ff - 0x3e4) return abstop == 0x7ff ? x - x : x;
    n = hm_reduce(x, abstop, &r, &rl) + 16;
    z = r * r;
    t3 = rl + r * z * (0x1.5555555555555p-2 + z * (0x1.111111111553cp-3 + z * (0x1.ba1b9f918ec6ap-5 + z * 0x1.667c123f554aep-6)));
    t = r + t3;
    T = hm_tan_tab[n & 31].hi;
    p = T * t;
    d = T + r;
    dlo = T - d + r + (hm_tan_tab[n & 31].lo + t3);
    if (!(n & 32)) return d + (dlo + (T + t) * p / (1.0 - p));   /* (T + t)/(1 - T*t) = T + t + (T + t)*T*t/(1 - T*t) */
    e = 1.0 - p;
    elo = 1.0 - e - p;
    inv = -1.0 / (d + dlo);
    q = hm_cut32(e * inv);   /* 21 bits of the quotient; the remainder is exact in two steps */
    d1 = hm_cut32(d);
    return q + (e + q * d1 + q * (d - d1) + (elo + q * dlo)) * inv;
}

/* ---- asin, acos (musl asin.c, acos.c, by way of Zig's std/math) ---- */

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

/* ---- atan, atan2 (written for Hooah) ----
   atan(q) = atan(c) + atan((q - c)/(1 + q*c)), c the middle of the 16th of a power of two that holds q; 1/16 <= q < 64 */
static const struct { double hi, lo; } hm_atan_tab[160] = {
    {0x1.07a2a58a0c16fp-4, 0x1.286a0aa8fbfd2p-58}, {0x1.1790a88aca931p-4, 0x1.c57fd08281008p-58}, {0x1.277c80c02ec4dp-4, 0x1.869be03c4d7fp-58}, {0x1.37660f1a6b5d8p-4, 0x1.00c2bea115efp-58},
    {0x1.474d34a4bbb9dp-4, -0x1.0d3965910af34p-62}, {0x1.5731d286c4ecbp-4, -0x1.e6e754b5c9fdp-59}, {0x1.6713ca05f38b3p-4, 0x1.8844be8e0089bp-61}, {0x1.76f2fc86d613dp-4, -0x1.0517b6267cdb9p-59},
    {0x1.86cf4b8e73cbfp-4, -0x1.dcdd915cf736bp-58}, {0x1.96a898c39fefbp-4, -0x1.1cfa6eef407cep-58}, {0x1.a67ec5f04910ap-4, 0x1.9eda51bd12082p-58}, {0x1.b651b502c480ap-4, -0x1.c46fc87331bap-58},
    {0x1.c621480f15a6ap-4, -0x1.cfccaa3f6687p-60}, {0x1.d5ed6150311dcp-4, 0x1.eb3fd6855286cp-59}, {0x1.e5b5e3293b7cfp-4, 0x1.d4aae80ff2fd5p-59}, {0x1.f57ab026c3a9p-4, -0x1.c26c3afc8b17ap-59},
    {0x1.068d584212b3ep-3, -0x1.9e2d283019bfdp-57}, {0x1.164654106085p-3, 0x1.6bcee8ae7ea92p-57}, {0x1.25f6e171a535cp-3, 0x1.7c6d7bde1a31p-57}, {0x1.359e8edeb99a4p-3, -0x1.a5fd74e4604c6p-57},
    {0x1.453cec6092a9ep-3, 0x1.1f653b3a5a78bp-57}, {0x1.54d18ba11570ap-3, 0x1.18282f2884073p-57}, {0x1.645bfffb3aa74p-3, -0x1.f536b677c2cb4p-60}, {0x1.73dbde8a7d202p-3, -0x1.5ad0f6d4a665dp-58},
    {0x1.8350be398ebc8p-3, -0x1.5a91332b9c90dp-58}, {0x1.92ba37d050272p-3, -0x1.0d3ded0ff4764p-57}, {0x1.a217e601081a6p-3, -0x1.0def8a60af374p-57}, {0x1.b1696574d780cp-3, -0x1.85ab8fc15a673p-58},
    {0x1.c0ae54d768467p-3, -0x1.04cdbf55f26dcp-57}, {0x1.cfe654e1d5395p-3, 0x1.47b9a3f71eafbp-57}, {0x1.df110864c9d9ep-3, -0x1.5818b53bf4781p-60}, {0x1.ee2e1451d980dp-3, -0x1.9a7708c46ba91p-58},
    {0x1.025fa510665b6p-2, -0x1.672df6832fa48p-56}, {0x1.1151a362431cap-2, -0x1.4dc8dc9077b9fp-56}, {0x1.2025567e47c96p-2, -0x1.1832328f4290ep-57}, {0x1.2ed987a823cfep-2, 0x1.b91258ea012cap-57},
    {0x1.3d6d129271134p-2, 0x1.137ca41cc958ap-56}, {0x1.4bdee586890e7p-2, -0x1.e4dc77c22a757p-57}, {0x1.5a2e0175e0f4ep-2, 0x1.13b7a8f82e457p-56}, {0x1.685979f5fa6fep-2, -0x1.257814d1ada9cp-59},
    {0x1.7660752817502p-2, -0x1.dd11791cc76p-59}, {0x1.84422b8df95d7p-2, 0x1.d76a0299b41b6p-56}, {0x1.91fde7cd0c662p-2, 0x1.1074188054b53p-56}, {0x1.9f93066168002p-2, -0x1.c827047c9439ap-56},
    {0x1.ad00f5422058bp-2, 0x1.fc4c33891d2e8p-56}, {0x1.ba473378624a5p-2, 0x1.519a1b46e4affp-56}, {0x1.c76550aad71f9p-2, -0x1.74b8bff7043e4p-56}, {0x1.d45aec9ec862bp-2, 0x1.89421163ef92dp-57},
    {0x1.e77eb7f175a34p-2, 0x1.0e53dc1bf3435p-56}, {0x1.0039c73c1a40cp-1, -0x1.b32c949c9d593p-55}, {0x1.0c6145b5b43dap-1, 0x1.974fa13b5404fp-58}, {0x1.1835a88be7c13p-1, 0x1.c621cec00c301p-55},
    {0x1.23b71e2cc9e6ap-1, 0x1.c421c9f38224ep-57}, {0x1.2ee628406cbcap-1, 0x1.c5d5e9ff0cf8dp-55}, {0x1.39c391cd4171ap-1, -0x1.2304331d8bf46p-55}, {0x1.445065b795b56p-1, -0x1.f76d0163f79c8p-56},
    {0x1.4e8de5bb6ec04p-1, 0x1.4a33dbeb3796cp-55}, {0x1.587d81f732fbbp-1, -0x1.5e5c9d8c5a95p-56}, {0x1.6220d115d7b8ep-1, -0x1.2b785350ee8c1p-57}, {0x1.6b798920b3d99p-1, -0x1.a80386188c50ep-55},
    {0x1.748978fba8e0fp-1, 0x1.7b2a6165884a1p-59}, {0x1.7d528289fa093p-1, 0x1.560821e2f3aa9p-55}, {0x1.85d69576cc2c5p-1, 0x1.6b66e7fc8b8c3p-57}, {0x1.8e17aa99cc05ep-1, -0x1.ec182ab042f61p-56},
    {0x1.9a000a935bd8ep-1, 0x1.59411df0dccefp-56}, {0x1.a908afa5b1d4ap-1, -0x1.5d7be5d5f808bp-56}, {0x1.b7291b4e25bdap-1, -0x1.c49cc26e6366p-56}, {0x1.c470abf2d3d01p-1, 0x1.6a61dbf199479p-56},
    {0x1.d0ee2253886a6p-1, 0x1.2c9f73793ddedp-55}, {0x1.dcaf82dc1a6f4p-1, -0x1.f99cb3ddd479p-55}, {0x1.e7c2042350f87p-1, -0x1.0e14d8d5a7dd8p-57}, {0x1.f232073aeb172p-1, -0x1.5f5b3a2cdfc2cp-55},
    {0x1.fc0b171ec926cp-1, -0x1.3337369af334fp-58}, {0x1.02abf692f6d0cp+0, -0x1.7e03a29351e05p-54}, {0x1.07113c6a93a21p+0, 0x1.c2bc4d3a3e69fp-56}, {0x1.0b39f4eca23aep+0, 0x1.25934545c016cp-54},
    {0x1.0f2a5d9fff026p+0, 0x1.e6ac2e9161719p-55}, {0x1.12e65fa32aaedp+0, -0x1.f25b08b14d8d6p-54}, {0x1.167195a203265p+0, 0x1.1a5aca105c6aep-54}, {0x1.19cf51b0603ddp+0, -0x1.4b79cf12e503dp-55},
    {0x1.1e8d473c5d5cap+0, 0x1.40b5b2505c143p-54}, {0x1.245b4faf23111p+0, -0x1.bcadba0fe318bp-54}, {0x1.29a33f97bdbeap+0, 0x1.20768f82d028dp-54}, {0x1.2e75728833a54p+0, 0x1.16e3ef7326bdap-56},
    {0x1.32dfe01c11c21p+0, 0x1.cb1af39d75eb5p-54}, {0x1.36ee7f2a24644p+0, -0x1.2c820975621fbp-54}, {0x1.3aab98641f26bp+0, -0x1.dc349cc175bc7p-55}, {0x1.3e200aea00d99p+0, -0x1.4794dda3dc8fbp-54},
    {0x1.41538521b2f98p+0, 0x1.b0a24edb2ee98p-57}, {0x1.444cb3d7d780cp+0, 0x1.84edbdae1963fp-54}, {0x1.4711695fedde2p+0, -0x1.369e22089162cp-55}, {0x1.49a6be20c3a52p+0, 0x1.61f86cbdae1abp-54},
    {0x1.4c112bb9f7c63p+0, 0x1.f746650006c33p-57}, {0x1.4e54a3b8e6cf8p+0, -0x1.546673bfb75fp-55}, {0x1.5074a2a612ac3p+0, -0x1.70b6f0046b39p-55}, {0x1.5274400eea72bp+0, -0x1.c8ca264844338p-54},
    {0x1.553ce48a04765p+0, -0x1.fb2a15b01af76p-55}, {0x1.58990974dfc9bp+0, -0x1.38724877fdf56p-54}, {0x1.5b9c9494c0d73p+0, -0x1.dbb3cb11f72aep-56}, {0x1.5e545b9b1a4c8p+0, -0x1.b1f8afb3dd31dp-54},
    {0x1.60cadf03e444dp+0, -0x1.1cafc7209e76bp-54}, {0x1.6308ca2a1ee29p+0, 0x1.69afbaa88c2dcp-55}, {0x1.6515542adf35bp+0, 0x1.1abca6117c655p-54}, {0x1.66f689fe6ecd7p+0, 0x1.296b3ad3ab6dap-56},
    {0x1.68b187b9d2c61p+0, -0x1.e65414ed76ae6p-54}, {0x1.6a4aa53aac449p+0, -0x1.4371a18cdc2a7p-55}, {0x1.6bc59952bf3b1p+0, 0x1.977d7c13d209cp-56}, {0x1.6d2595b4f5943p+0, 0x1.6d3e45139467ep-54},
    {0x1.6e6d5d4f4d24bp+0, 0x1.bc3dadd1ee93fp-58}, {0x1.6f9f5650fd3efp+0, 0x1.9b070ed3f43e4p-54}, {0x1.70bd98cd96433p+0, 0x1.a965f981024a8p-58}, {0x1.71c9fab4414b2p+0, 0x1.ed22abd9c91bcp-54},
    {0x1.733e83ec95ff3p+0, 0x1.daa1cb741b5afp-54}, {0x1.74fe3c2f08578p+0, -0x1.85702971de777p-55}, {0x1.768e250aec6fcp+0, 0x1.7d3c945f7481bp-55}, {0x1.77f57d148f11cp+0, -0x1.2113a4a1ff42dp-56},
    {0x1.793a1f5a56d14p+0, -0x1.436a317c1ec5p-54}, {0x1.7a60d4728e3dap+0, -0x1.3ccc36faf1683p-54}, {0x1.7b6d8e630ad5ep+0, 0x1.8a1b0e4f4fe5bp-55}, {0x1.7c63958a05d02p+0, -0x1.47cce616ff378p-54},
    {0x1.7d45aab9c6633p+0, -0x1.8eca10bf2b832p-54}, {0x1.7e16216f80625p+0, 0x1.df2f346b6593dp-56}, {0x1.7ed6f431b596fp+0, -0x1.cc4ff0c22192ep-57}, {0x1.7f89d48cc7f43p+0, 0x1.eb24ac99c7f13p-56},
    {0x1.803037bd17135p+0, -0x1.d61a03be8ededp-54}, {0x1.80cb60cd9f7edp+0, -0x1.e3611150d62acp-54}, {0x1.815c68beac681p+0, 0x1.733b941c0a1cp-54}, {0x1.81e445233973dp+0, -0x1.5943116be80adp-55},
    {0x1.82a0ae7eef9ffp+0, 0x1.a66d9699385eap-56}, {0x1.8382dca698943p+0, -0x1.7059a8c1fe6b2p-54}, {0x1.844caa6e36176p+0, -0x1.b87e5ac7e2cd4p-55}, {0x1.8501d43dec744p+0, -0x1.978349c4bab71p-54},
    {0x1.85a55cb2f0384p+0, 0x1.f0fb0a6f20ff2p-55}, {0x1.8639b79e21172p+0, 0x1.e89b524089f11p-54}, {0x1.86c0e99b54aa8p+0, 0x1.0fdfd986dcdbdp-54}, {0x1.873c9fa1e3b82p+0, 0x1.1e6af79236efbp-54},
    {0x1.87ae40d675cb3p+0, 0x1.d61a71dadc304p-54}, {0x1.8816fc2fd657ap+0, 0x1.890d9a056105ep-54}, {0x1.8877d307f1995p+0, -0x1.ee5d82c86da8dp-54}, {0x1.88d1a160b268fp+0, -0x1.a7444820f31c2p-55},
    {0x1.8925246ca8b4cp+0, 0x1.1373d282bba8bp-54}, {0x1.8972ffc482372p+0, -0x1.b05c71dab726p-56}, {0x1.89bbc196ec7fep+0, 0x1.c232ab696e88fp-54}, {0x1.89ffe60cd476ep+0, -0x1.f3ca250b7d564p-55},
    {0x1.8a5e605023121p+0, 0x1.d8fd1b8c0ba6ap-54}, {0x1.8acfc29bfd496p+0, 0x1.ab90a256eee99p-54}, {0x1.8b34e55aadb0bp+0, 0x1.363eeb95499bap-55}, {0x1.8b8faa7b0a723p+0, 0x1.16810fed9dc02p-55},
    {0x1.8be195fd5d56cp+0, -0x1.59cf0623e906p-61}, {0x1.8c2be3c4b60d8p+0, 0x1.515de92ddf0a4p-55}, {0x1.8c6f9798d1971p+0, 0x1.32642664559e2p-54}, {0x1.8cad891303322p+0, -0x1.ea07cc8a6828ep-54},
    {0x1.8ce66ca04c5bp+0, -0x1.97335c3967b63p-54}, {0x1.8d1ada6566ed2p+0, -0x1.58febcbef293ap-57}, {0x1.8d4b5393c8053p+0, -0x1.e740e340636f9p-57}, {0x1.8d7846951342fp+0, -0x1.e134d10f18b09p-55},
    {0x1.8da21256028f4p+0, -0x1.b8321f8acd947p-54}, {0x1.8dc908e5fe989p+0, -0x1.05df57376e4d1p-54}, {0x1.8ded7192b0f61p+0, 0x1.e21b0f53af0e4p-59}, {0x1.8e0f8a9ce0f88p+0, -0x1.daba15818f0a1p-58},
};
static inline double hm_atan_r3(double r) {   /* atan(r) - r, |r| <= 1/64 */
    double z = r * r;
    return r * z * (-0x1.55555555551c7p-2 + z * (0x1.999999199999ap-3 + z * -0x1.247cf3cf3cf3dp-3));
}
static inline double hm_atan_small(double r) {   /* atan(r) - r, |r| <= 1/16 */
    double z = r * r, w = z * z;
    return r * z * (-0x1.5555555555555p-2 + z * 0x1.999999999999ap-3 + w * (-0x1.2492492492492p-3 + z * 0x1.c71c71c71c71cp-4) +
           w * w * (-0x1.745d1745d1746p-4 + z * 0x1.3b13b13b13b14p-4 + w * -0x1.1111111111111p-4));
}
#define HM_ATAN_NODE(q) (int)((hm_bits(q) >> 48) - (0x3fb0ULL)); c = hm_dbl((hm_bits(q) & 0xffff000000000000ULL) | 0x0000800000000000ULL)

static double hua_m_atan(double x) {
    double a = fabs(x), c, r, v;
    int i;
    if (a >= 0.0625 && a < 64.0) {
        i = HM_ATAN_NODE(a);
        r = (a - c) / (1.0 + a * c);
        v = hm_atan_tab[i].hi + (r + (hm_atan_tab[i].lo + hm_atan_r3(r)));
    } else if (a < 0.0625) {
        if (a < 0x1p-27) return x;
        v = a + hm_atan_small(a);
    } else {
        if (x != x) return x;
        r = -1.0 / a;
        v = 0x1.921fb54442d18p+0 + (r + (0x1.1a62633145c07p-54 + hm_atan_r3(r)));
    }
    return hm_bits(x) >> 63 ? -v : v;
}
static double hua_m_atan2(double y, double x) {
    const double pi = 0x1.921fb54442d18p+1, pi_lo = 0x1.1a62633145c07p-53;
    double ax = fabs(x), ay = fabs(y), q, c, r, t, w, v, xh, d;
    uint32_t ex = hm_top12(ax), ey = hm_top12(ay);
    int i;
    if (ex - 0x200 >= 0x3ff || ey - 0x200 >= 0x3ff) {   /* zero, inf, nan, or far from 1 */
        if (x != x || y != y) return x + y;
        if (y == 0.0) { v = hm_bits(x) >> 63 ? pi : 0.0; return hm_bits(y) >> 63 ? -v : v; }
        if (x == 0.0) return y < 0 ? -pi / 2 : pi / 2;
        if (ex == 0x7ff) {
            v = ey == 0x7ff ? (x < 0 ? 3 * pi / 4 : pi / 4) : (x < 0 ? pi : 0.0);
            return y < 0 ? -v : v;
        }
        if (ey == 0x7ff || (int)(ey - ex) > 100) return y < 0 ? -pi / 2 : pi / 2;
        if ((int)(ex - ey) > 100) {   /* the scaling below could lose y */
            v = x < 0 ? pi : ay / ax;
            return y < 0 ? -v : v;
        }
        d = ex >= 0x3ff ? 0x1p-600 : 0x1p600;   /* exact: the other one is within 2^100 */
        ax *= d;
        ay *= d;
        if (x > 0 && fabs(y) / fabs(x) < 0x1p-27) { v = fabs(y) / fabs(x); return y < 0 ? -v : v; }
    }
    q = ay / ax;
    xh = hm_cut32(ax);
    if (q >= 0.0625 && q < 64.0) {
        i = HM_ATAN_NODE(q);
        r = (ay - c * xh - c * (ax - xh)) / (ax + c * ay);
        t = hm_atan_tab[i].hi;
        w = r + (hm_atan_tab[i].lo + hm_atan_r3(r));
    } else if (q < 0.0625) {
        t = hm_cut32(q);   /* q = t + the remainder of the division */
        w = (ay - t * xh - t * (ax - xh)) / ax + hm_atan_small(q);
    } else {
        r = -ax / ay;
        t = 0x1.921fb54442d18p+0;
        w = r + (0x1.1a62633145c07p-54 + hm_atan_r3(r));
    }
    if (hm_bits(x) >> 63) {
        v = pi - t;
        v = v + (pi - v - t + (pi_lo - w));
    } else v = t + w;
    return hm_bits(y) >> 63 ? -v : v;
}

#endif
