/* Copyright (C) 2011, 2012 The uOFW team
   See the file COPYING for copying permission.
*/

#ifndef HASH_H
#define	HASH_H

#include "common_header.h"

#include "clibUtils.h"

#ifdef	__cplusplus
extern "C" {
#endif

/*
 * Computes the hash
 *  $H(S) = qx^{rn} + \sum\limits_{i=1}^n x^{r(n-i)}s_{i-1}$
 *  or recursively: $H_n(S) = x^rH_{n-1}+s_{n-1}$
 *  with $H_0 = q$
 * @param str - The character array to hash
 * @param radix - 
 * @param hashTableSize - the size of the corresponding hash table
 * 
 * Returns the index in the hash table where the array can be found
 */
static __inline__ u32 getCyclicPolynomialHash(const char *str, u32 radix, u32 hashTableSize)
{
    u32 len;
    u32 hash;

    len = strlen(str);
    hash = len;
    /* Computes sum from i = 0 to len of x^(r(n-i))*toHash[i] */
    while (len-- != 0)
        hash = (hash << radix | hash >> (8 * sizeof(u32) - radix)) ^ *str++; //x^r * hash + toHash[i]

    return (hash ^ (hash >> 8) ^ (hash >> 16) ^ (hash >> 24)) & (hashTableSize - 1);
}


#ifdef	__cplusplus
}
#endif

#endif	/* HASH_H */

