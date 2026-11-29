// VFPv2 decoder. Only source: ARM ARM (ARMv7-A/R, DDI 0406C.d) chapter A7 and the instruction
// pages it points at in A8.8, with VFPExpandImm from A2.7.5; each rule names its section. A
// word outside a row this build models is refused by name — a plausible misdecode propagates.
// Decode only: nothing here evaluates a floating-point operation, picks a rounding mode or
// reads FPSCR (AGENTS.md §1).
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
  if (space == 6) {  // bits[27:24] = 110P: A7.6, whose Table A7-19 keys this whole space on
                     // bits[24:20] — so bit 24 is not a spare, it selects the instruction class.
    if (!((word >> 24) & 1u)) {  // bit 24 = 0: never a single register, whatever the other bits.
      if (!((word >> 23) & 1u))  // bit 23 = 0 leaves one row here: the 64-bit core transfer.
        return ((word >> 21) & 3u) == 2u  // bits[22:21] = 01: the 0010x row of Table A7-19
                   ? refuse(out, Status::unsupported,
                            "VMOV between two ARM core registers and a doubleword (A7.9), "
                            "not decoded")
                   : refuse(out, Status::unallocated,
                            "A7.6 Table A7-19 has no row here, so the word is UNDEFINED");
      // bit 23 = 1: VLDM/VSTM, or VPUSH/VPOP when Rn = 1101 — a register list with its own
      // count and base-update rule, which this slice does not model.
      return refuse(out, Status::unsupported,
                    "VFP multiple load/store register list (VLDM/VSTM, A7.6 Table A7-19, "
                    "bit 24 = 0): not decoded");
    }
    // W (bit 21) set with bit 24 = 1 is the writeback register-list row, and needs bit 23 = 0.
    if (word & (1u << 21)) {
      if (word & (1u << 23))
        return refuse(out, Status::unallocated,
                      "A7.6 Table A7-19 has no row here, so the word is UNDEFINED");
      return refuse(out, Status::unsupported,
                    "VFP multiple load/store (VLDM/VSTM/VPUSH/VPOP, A7.6 Table A7-19), not decoded");
    }
    if (sz)
      return refuse(out, Status::unsupported, "double-precision VLDR/VSTR (sz = 1), not decoded");
    out->form = VForm::load_store;
    out->load = ((word >> 20) & 1u) != 0;
    out->mnemonic = out->load ? "VLDR" : "VSTR";
    out->add = ((word >> 23) & 1u) != 0;  // U
    out->rn = uint8_t((word >> 16) & 0xfu);
    out->vd = single(word, 12, 22);
    out->offset = (word & 0xffu) * 4u;
    return out->status;
  }
  if (word & (1u << 4)) {  // bits[27:24] = 1110 with bit 4: a register transfer (A7.8)
    // Table A7-22 keys this space on L, C (bit 8), A (bits[23:21]) and B (bits[6:5]) — bit 7 is
    // not one of its columns, because each row owns it: on the cp10 core-transfer row it is N, the
    // last bit of the single register number (A8.8.344, n = UInt(Vn:N)), and on the cp10 system
    // row it is a fixed (0) (A8.8.349, A8.8.350), so it is checked only where its row fixes it.
    if ((word >> 5) & 3u)
      return refuse(out, Status::unallocated,
                    "A7.8 transfer space: bits[6:5] are (0) on the cp10 rows (A8.8.344, "
                    "A8.8.349) and select NEON's scalar rows on cp11 (Table A7-22), so a set "
                    "bit is UNPREDICTABLE (A5.1.2) or NEON, not VFPv2");
    // C (bit 8) is not sz in this space. A7.8's Table A7-22 gives its C = 1 rows to the 8, 16 and
    // 32-bit scalar transfers — A8.8.342 (ARM core register to scalar) and A8.8.343 (scalar to ARM
    // core register) — and the word forms of both are VFPv2 (`opc1:opc2 == '0x00'`,
    // `U:opc1:opc2 == '00x00'`). One refusal covers the branch, so it names the rows rather than
    // one sub-encoding: inside it, the byte and halfword forms are Advanced SIMD only and the
    // A = 1xx words on the to-scalar row have no Table A7-22 row at all, and this slice refuses
    // them together.
    if (sz)
      return refuse(out, Status::unsupported,
                    "A7.8 Table A7-22, C = 1: the scalar transfers VMOV (ARM core register to "
                    "scalar, A8.8.342) and VMOV (scalar to ARM core register, A8.8.343), VFPv2 "
                    "in word form, not decoded");
    if (((word >> 21) & 7u) == 7u) {  // bits[23:21] = 111: Table A7-22, L (20) picks the way
      // A8.8.349/A8.8.350 fix bits[7:5] = 000 and bits[3:0] = 0000; bits[19:16] is the system
      // register, whose encodings B9.3.21 gives (0 = FPSID, 1 = FPSCR, 6/7 = MVFR1/0, 8 = FPEXC,
      // 001x/010x UNPREDICTABLE), so it is recorded, not pinned to 1.
      if (word & (1u << 7))
        return refuse(out, Status::unallocated,
                      "A8.8.349/A8.8.350 VMRS/VMSR: bit 7 is (0), so a set bit is "
                      "UNPREDICTABLE (A5.1.2)");
      if (word & 0xfu)
        return refuse(out, Status::unallocated,
                      "A8.8.349/A8.8.350 VMRS/VMSR: bits[3:0] are (0), so a set bit is "
                      "UNPREDICTABLE (A5.1.2)");
      out->form = VForm::core_transfer;
      out->load = ((word >> 20) & 1u) != 0;
      out->mnemonic = out->load ? "VMRS" : "VMSR";
      out->sysreg = uint8_t((word >> 16) & 0xfu);
      out->rt = uint8_t((word >> 12) & 0xfu);
      return out->status;
    }
    if (((word >> 21) & 7u) == 0u)  // MRC/MCR against cp10: A7.8's core <-> single moves
      return refuse(out, Status::unsupported,
                    "VMOV between ARM core and single (MRC/MCR, A8.8.344): bit 7 is its N field, "
                    "so a set bit names a register, not a fault");
    return refuse(out, Status::unsupported, "coprocessor register transfer with no VFPv2 form (A7.8)");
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
      return refuse(out, Status::unallocated,
                    "A8.8.340 VMOV (immediate): bits[7:5] are (0), so a set bit is "
                    "UNPREDICTABLE (A5.1.2)");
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
    // A8.8.304: E (bit 7) is a free field on both rows — 0 is VCMP (quiet), 1 is VCMPE — so
    // it is not a fixed bit. The zero row fixes bit 5 and bits[3:0] instead (T2/A2).
    if (vn_field == 5) {
      if (word & (1u << 5))
        return refuse(out, Status::unallocated,
                      "A8.8.304 VCMP against #0.0: bits[5] and bits[3:0] are (0), so a set bit "
                      "is UNPREDICTABLE (A5.1.2)");
      if (word & 0xfu)
        return refuse(out, Status::unallocated,
                      "A8.8.304 VCMP against #0.0: imm4 (bits[3:0]) is (0), so a set bit is "
                      "UNPREDICTABLE (A5.1.2)");
    }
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
