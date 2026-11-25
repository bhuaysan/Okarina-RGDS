// VFPv2 decoder. Only source: ARM ARM (ARMv7-A/R, DDI 0406C) chapter A7, with VFPExpandImm from
// A2.7.5; each rule names its section. Decode only: nothing here evaluates a floating-point
// operation, picks a rounding mode or reads FPSCR (AGENTS.md §2).
#include "vfp.h"
namespace recomp {
namespace vfp {
namespace {
// A2.7.5 VFPExpandImm, single precision: sign = imm8<7>; imm32<30:25> = NOT(imm8<6>) :
// Replicate(imm8<6>, 5); imm32<24:0> = imm8<5:0> : Zeros(19) — so 0x70 is 1.0, 0x00 is 2.0.
uint32_t expand_imm(uint32_t imm8) {
  const uint32_t e = (imm8 >> 6) & 1u;
  return (((imm8 >> 7) & 1u) << 31) | ((e ^ 1u) << 30) | (e ? 0x1fu << 25 : 0u) |
         ((imm8 & 0x3fu) << 19);
}
// A7.5: the 4-bit field names the d-register, D/N/M its half: s = (field << 1) | high bit.
uint8_t single(uint32_t word, uint32_t lsb, uint32_t high) {
  return uint8_t((((word >> lsb) & 0xfu) << 1) | ((word >> high) & 1u));
}

Status refuse(VDecoded* out, Status status, const char* reason) {
  out->status = status;
  out->reason = reason;
  return status;
}
}  // namespace
Status decode(uint32_t word, VDecoded* out) {
  *out = VDecoded{};
  out->word = word;
  out->cond = uint8_t(word >> 28);
  const bool sz = ((word >> 8) & 1u) != 0;  // cp11: the double-precision half of VFP
  // A5.1.1: cond == 1111 selects no A7 table; in ARMv6K that space is NEON, not a VFPv2 gap.
  if (out->cond == 0xf)
    return refuse(out, Status::unsupported,
                  ((word >> 25) & 7u) == 1u
                      ? "NEON (advanced SIMD) data-processing (A5.7): a different instruction "
                        "set, not a VFPv2 gap"
                      : "unconditional instruction space (A5.7), not VFPv2");
  // Both VFP spaces carry the coprocessor number in bits[11:8]: 1010 is cp10, 1011 cp11.
  if (((word >> 9) & 7u) != 5u)
    return refuse(out, Status::unsupported, "coprocessor other than cp10/cp11 (A5.6), not VFP");
  const uint32_t space = (word >> 25) & 7u;  // bits[27:25], Table A5-1
  if (space != 6 && space != 7)
    return refuse(out, Status::unsupported, "not a coprocessor-space word (A5.1), so not VFP");
  if (space == 7 && (word & (1u << 24)))
    return refuse(out, Status::unsupported, "SVC (A5.6), not VFP");
  if (space == 6) {  // bits[27:24] = 110P: A7.6 VLDR/VSTR — or the register-list forms
    // W (bit 21) means A7.7's VLDM/VSTM/VPUSH/VPOP: a prologue push read as one VLDR.
    if (word & (1u << 21))
      return refuse(out, Status::unsupported,
                    "VFP multiple load/store (VLDM/VSTM/VPUSH/VPOP, A7.7), not decoded");
    if (sz)
      return refuse(out, Status::unsupported, "double-precision VLDR/VSTR (sz = 1), not decoded");
    out->form = VForm::load_store;
    out->load = ((word >> 20) & 1u) != 0;
    out->mnemonic = out->load ? "VLDR" : "VSTR";
    out->pre = ((word >> 24) & 1u) != 0;  // P
    out->add = ((word >> 23) & 1u) != 0;  // U
    out->rn = uint8_t((word >> 16) & 0xfu);
    out->vd = single(word, 12, 22);
    out->offset = (word & 0xffu) * 4u;
    return out->status;
  }
  if (word & (1u << 4)) {  // bits[27:24] = 1110 with bit 4: a register transfer (A7.5)
    // A7.5 fixes bits[6:5] = 00; bit 7 is the s-register's high bit.
    if ((word >> 5) & 3u)
      return refuse(out, Status::unallocated,
                    "A7.5 transfer space: bits[6:5] must be 00, so no VFP form assigns this");
    if (sz)  // cp11: the 64-bit transfer
      return refuse(out, Status::unsupported, "64-bit VMRS/VMSR (sz = 1): VFPv2 has it");
    if (((word >> 21) & 7u) == 7u) {  // bits[23:21] = 111: VMRS when L (bit 20) is set
      out->form = VForm::core_transfer;
      out->load = ((word >> 20) & 1u) != 0;
      out->mnemonic = out->load ? "VMRS" : "VMSR";
      out->sysreg = uint8_t((word >> 16) & 0xfu);  // 1 = FPSCR
      out->rt = uint8_t((word >> 12) & 0xfu);
      return out->status;
    }
    if (((word >> 21) & 7u) == 0u)  // MRC/MCR against cp10: A7.5's core <-> single moves
      return refuse(out, Status::unsupported, "VMOV between ARM core and single (MRC/MCR, A7.5)");
    return refuse(out, Status::unsupported, "coprocessor register transfer with no VFPv2 form (A7.5)");
  }
  if (sz) return refuse(out, Status::unsupported, "double-precision VFP data-processing (sz = 1)");
  const uint32_t op = (((word >> 23) & 1u) << 2) | ((word >> 20) & 3u);  // A7.5, bit 22 is D
  const bool opc3 = ((word >> 6) & 1u) != 0;  // bit 6 negates a multiply, or picks VSUB
  if (op == 2 && opc3) return refuse(out, Status::unsupported, "VNMUL (A7.5), not decoded");
  if (op == 4 && opc3)  // VDIV has no bit-6 form: qemu and llvm both refuse the word
    return refuse(out, Status::unallocated, "A7.5 VDIV: bit 6 must be 0, so no form assigns this");
  if (op == 2 || op == 3 || op == 4) {  // VMUL, VADD/VSUB, VDIV
    out->form = VForm::data_proc;
    out->mnemonic = op == 4 ? "VDIV" : (op == 2 ? "VMUL" : (opc3 ? "VSUB" : "VADD"));
    out->vd = single(word, 12, 22);
    out->vn = single(word, 16, 7);
    out->vm = single(word, 0, 5);
    return out->status;
  }
  if (op != 7)  // 000, 001, 101, 110: real multiply-add rows this build does not decode
    return refuse(out, Status::unsupported, "VMLA/VNMLS/VFNMS/VFMA (A7.5), not decoded here");
  // op == 7: A7.5's third group, keyed by bits[7:6] and [19:16] (Vn, or an immediate).
  const uint32_t vn_field = (word >> 16) & 0xfu;
  if (!opc3) {  // bits[7:6] = 00: VMOV (immediate), which needs bits[7:5] = 000
    if ((word >> 5) & 7u)
      return refuse(out, Status::unallocated, "A7.5 VMOV immediate needs bits[7:5] = 000");
    out->form = VForm::move_imm;
    out->mnemonic = "VMOV";
    out->vd = single(word, 12, 22);
    out->imm = expand_imm((vn_field << 4) | (word & 0xfu));  // imm8 = imm4H:imm4L
    return out->status;
  }
  // bit 6 set: VMOV (register, bit 7 clear), VCMP/VCMPE (bit 7 = E), or a unary form.
  const bool bit7 = ((word >> 7) & 1u) != 0;
  if (vn_field == 0 && !bit7) {
    out->form = VForm::move_reg;
    out->mnemonic = "VMOV";
    out->vd = single(word, 12, 22);
    out->vm = single(word, 0, 5);
    return out->status;
  }
  if (vn_field == 4 || vn_field == 5) {
    if (vn_field == 5 && (word & 0xfu) != 0)  // #0.0: A7.5 fixes imm4 = 0000 in this row
      return refuse(out, Status::unallocated, "A7.5 VCMP against #0.0: imm4 must be 0000");
    out->form = VForm::compare;
    out->mnemonic = "VCMP";
    out->vd = single(word, 12, 22);
    out->exact = bit7;
    if (vn_field == 5) out->compare_zero = true;
    else out->vm = single(word, 0, 5);
    return out->status;
  }
  return refuse(out, Status::unsupported, "VFP unary and misc forms (VSQRT/VCVT/VABS/VNEG, A7.5)");
}

}  // namespace vfp
}  // namespace recomp
