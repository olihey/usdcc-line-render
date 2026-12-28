// Smear frames: what the adapter and the filter of this library share. A prim's container `lineSmear` in Hydra
// has what the prim itself says about its motion and about a smear, each only if someone authored it.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/tf/staticTokens.h>

PXR_NAMESPACE_OPEN_SCOPE

// In the container: `motion` is line:motion, `joints` is line:motion:joints, `length` is line:motion:length, `lead`
// is line:motion:lead and `threshold` is line:motion:smearThreshold. `smear` is the value of line:motion that asks
// for one.
#define USDCC_SMEAR_TOKENS \
    (lineSmear)            \
    (motion)               \
    (joints)               \
    (length)               \
    (lead)                 \
    (threshold)            \
    (smear)

TF_DECLARE_PUBLIC_TOKENS(UsdccSmearTokens, USDCC_SMEAR_TOKENS);

PXR_NAMESPACE_CLOSE_SCOPE
