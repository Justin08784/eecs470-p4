#define ARENA_IMPLEMENTATION
#define DS_IMPLEMENTATION
#include "ds.h"

// #include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

// #define DW_NBYTES   8       // double word (= u64)
#define BIN_NBYTES  0x10000 // 65536 B
// #define BIN_NDW     0x2000  // 65536 B / (8B/dw) = 8192 dw
#define NREGS       32

// #define MAX_NINSNS  1000
#define MAX_NINSNS  UINT64_MAX

// Bit-fields are listed LSB first: GCC and Clang allocate them from bit 0 on
// little-endian targets, the reverse of a SystemVerilog packed struct.
struct insn {
union {
    u32 raw;

    struct {
        u32 opcode  : 7;
        u32         : 25;
    };

    struct {
        u32         : 7;  // [6:0]
        u32 rd      : 5;  // [11:7]   destination register
        u32 funct3  : 3;  // [14:12]
        u32 rs1     : 5;  // [19:15]  source register 1
        u32 rs2     : 5;  // [24:20]  source register 2
        u32 funct7  : 7;  // [31:25]
    } r; // register-to-register instructions

    struct {
        u32         : 7;  // [6:0]
        u32 rd      : 5;  // [11:7]   destination register
        u32 funct3  : 3;  // [14:12]
        u32 rs1     : 5;  // [19:15]  source register 1 (used as address base)
        u32 imm     : 12; // [31:20]  immediate value for calculating address
    } i; // immediate or load instructions

    struct {
        u32         : 7;  // [6:0]
        u32 set     : 5;  // [11:7]   offset[4:0] for calculating address
        u32 funct3  : 3;  // [14:12]
        u32 rs1     : 5;  // [19:15]  source register 1 (used as address base)
        u32 rs2     : 5;  // [24:20]  source register 2
        u32 off     : 7;  // [31:25]  offset[11:5] for calculating address
    } s; // store instructions

    struct {
        u32         : 7;  // [6:0]
        u32 f       : 1;  // [7]      offset[11]
        u32 et      : 4;  // [11:8]   offset[4:1]
        u32 funct3  : 3;  // [14:12]
        u32 rs1     : 5;  // [19:15]  source register 1
        u32 rs2     : 5;  // [24:20]  source register 2
        u32 s       : 6;  // [30:25]  offset[10:5]
        u32 of      : 1;  // [31]     offset[12]
    } b; // branch instructions

    struct {
        u32         : 7;  // [6:0]
        u32 rd      : 5;  // [11:7]   destination register
        u32 imm     : 20; // [31:12]  immediate value
    } u; // upper-immediate instructions

    struct {
        u32         : 7;  // [6:0]
        u32 rd      : 5;  // [11:7]   destination register
        u32 f       : 8;  // [19:12]  offset[19:12]
        u32 s       : 1;  // [20]     offset[11]
        u32 et      : 10; // [30:21]  offset[10:1]
        u32 of      : 1;  // [31]     offset[20]
    } j; // jump instructions

    struct {
        u32         : 7;  // [6:0]
        u32 rd      : 5;  // [11:7]
        u32 funct3  : 3;  // [14:12]
        u32 rs1     : 5;  // [19:15]
        u32 rs2     : 5;  // [24:20]
        u32 rl      : 1;  // [25]
        u32 aq      : 1;  // [26]
        u32 funct5  : 5;  // [31:27]
    } a; // atomic instructions

    struct {
        u32         : 7;  // [6:0]
        u32 rd      : 5;  // [11:7]
        u32 funct3  : 3;  // [14:12]
        u32 rs1     : 5;  // [19:15]
        u32 csr     : 12; // [31:20]
    } sys; // system call instructions
};
};
_Static_assert(sizeof(struct insn) == 4, "union insn must be 32 bits");

enum opcode : u8 {
    OP_LUI      = 0b0110111,
    OP_AUIPC    = 0b0010111,
    OP_JAL      = 0b1101111,
    OP_JALR     = 0b1100111,
    OP_BRANCH   = 0b1100011,
    OP_LOAD     = 0b0000011,
    OP_STORE    = 0b0100011,
    OP_IMM      = 0b0010011,
    OP_R        = 0b0110011,
    OP_FENCE    = 0b0001111,
    OP_SYSTEM   = 0b1110011
};

enum branch_funct3 : u8 {
    FUNCT3_BEQ  = 0b000,
    FUNCT3_BNE  = 0b001,
    FUNCT3_BLT  = 0b100,
    FUNCT3_BGE  = 0b101,
    FUNCT3_BLTU = 0b110,
    FUNCT3_BGEU = 0b111
};

enum load_funct3 : u8 {
    FUNCT3_LB   = 0b000,
    FUNCT3_LH   = 0b001,
    FUNCT3_LW   = 0b010,
    FUNCT3_LBU  = 0b100,
    FUNCT3_LHU  = 0b101
};

// enum store_funct3 : u8 {
//     FUNCT3_SB   = 0b000,
//     FUNCT3_SH   = 0b001,
//     FUNCT3_SW   = 0b010
// };

enum imm_funct3 : u8 {
    FUNCT3_ADDI = 0b000,
    FUNCT3_SLTI = 0b010,
    FUNCT3_SLTIU= 0b011,
    FUNCT3_XORI = 0b100,
    FUNCT3_ORI  = 0b110,
    FUNCT3_ANDI = 0b111,
    FUNCT3_SLLI = 0b001,
    FUNCT3_SRLI_OR_SRAI = 0b101
};

enum r_funct3 : u8 {
    FUNCT3_ADD_OR_SUB   = 0b000,
    FUNCT3_SLL          = 0b001,
    FUNCT3_SLT          = 0b010,
    FUNCT3_SLTU         = 0b011,
    FUNCT3_XOR          = 0b100,
    FUNCT3_SRL_OR_SRA   = 0b101,
    FUNCT3_OR           = 0b110,
    FUNCT3_AND          = 0b111
};

enum mul_funct3 : u8 {
    FUNCT3_MUL      = 0b000,
    FUNCT3_MULH     = 0b001,
    FUNCT3_MULHSU   = 0b010,
    FUNCT3_MULHU    = 0b011
    // FUNCT3_DIV      = 0b100,
    // FUNCT3_DIVU     = 0b101,
    // FUNCT3_REM      = 0b110,
    // FUNCT3_REMU     = 0b111
};

#define qry(insn, i)        (((insn).raw >> (i)) & 1)
#define signext_iimm(insn)  ((u32)((i32)(insn).raw >> 20))
#define signext_simm(insn)  (((u32)((i32)(insn).raw >> 20) & ~0x1fu)    /* [31:5]  <- sign, inst[31:25] */ \
                        |   (((insn).raw >> 7) & 0x1fu))               /* [4:0]   <- inst[11:7]       */
#define signext_bimm(insn)  (((u32)((i32)(insn).raw >> 31) << 12)      /* [31:12] <- sign (inst[31])  */ \
                        |   (((insn).raw << 4)  & 0x800u)              /* [11]    <- inst[7]          */ \
                        |   (((insn).raw >> 20) & 0x7e0u)              /* [10:5]  <- inst[30:25]      */ \
                        |   (((insn).raw >> 7)  & 0x1eu))              /* [4:1]   <- inst[11:8]       */
#define signext_uimm(insn)  ((insn).raw & 0xfffff000u)
#define signext_jimm(insn)  (((u32)((i32)(insn).raw >> 31) << 20)      /* [31:20] <- sign (inst[31])  */ \
                        |   ((insn).raw & 0xff000u)                    /* [19:12] <- inst[19:12]      */ \
                        |   (((insn).raw >> 9)  & 0x800u)              /* [11]    <- inst[20]         */ \
                        |   (((insn).raw >> 20) & 0x7feu))             /* [10:1]  <- inst[30:21]      */

#define WFI 0b00010000010100000000000001110011 

int main(int argc, char **argv)
{
    struct arena *persist   = arena_alloc(64*GB, 1*MB);
    struct arena *temp      = arena_alloc(64*GB, 1*MB);

    u8  *memB   = arena_push_array(persist, memB, BIN_NBYTES);
    u32 *memW   = (u32 *)memB;
    {
        FILE *bin_file;
        char **tmp_argv = argv + 1;
        u64 tmp_argc    = argc - 1;
        for (u64 i = 0; i < tmp_argc; i += 2) {
            if (!strcmp(tmp_argv[i], "-f")) bin_file = fopen(tmp_argv[i+1], "rb");
        }
        __Assert(bin_file);
        fseek(bin_file, 0L, SEEK_END);
        __Assert(ftell(bin_file) == BIN_NBYTES);
        rewind(bin_file);
        __Assert(fread(memB, sizeof(*memB), BIN_NBYTES, bin_file) == BIN_NBYTES);
    }

    // u64 *memDW  = (u64 *)memB;
    // for (u64 i = 0; i < 32; ++i) {
    //     printf("m[%8llx]: %016llx\n", DW_NBYTES*i, memDW[i]);
    // }

    u64 ninsns = 0;
    u32 pc = 0;
    u32 reg[NREGS] = {0};

    for (; ninsns < MAX_NINSNS; ++ninsns) {
        __Assert(((pc & 0b11)) == 0 && (pc < BIN_NBYTES)); // check word-aligned and within range
        struct insn insn = (struct insn){.raw = memW[pc >> 2]};

        const u32 pc_p4 = pc + 4;
        u32 pc_n = pc_p4;
        i8 halt = 0;
        switch (insn.opcode) {
        default:        __Trap_and_print("unknown opcode");
        case OP_LUI:    reg[insn.u.rd] = signext_uimm(insn);      break;
        case OP_AUIPC:  reg[insn.u.rd] = pc + signext_uimm(insn); break;
        case OP_JAL: {
            pc_n = pc + signext_jimm(insn);
            reg[insn.i.rd] = pc_p4;
            break;
        }
        case OP_JALR: {
            pc_n = (reg[insn.i.rs1] + signext_iimm(insn)) & ~1;
            reg[insn.i.rd] = pc_p4;
            break;
        }
        case OP_BRANCH: {
            u32 target = pc + signext_bimm(insn);
            u32 rs1 = reg[insn.b.rs1];
            u32 rs2 = reg[insn.b.rs2];
            i8 take;
            switch (insn.b.funct3) {
            default:            __Trap_and_print("unknown branch funct3");
            case FUNCT3_BEQ:    take = rs1 == rs2;              break;
            case FUNCT3_BNE:    take = rs1 != rs2;              break;
            case FUNCT3_BLT:    take = ((i32)rs1) <  ((i32)rs2);break;
            case FUNCT3_BGE:    take = ((i32)rs1) >= ((i32)rs2);break;
            case FUNCT3_BLTU:   take = rs1 < rs2;               break;
            case FUNCT3_BGEU:   take = rs1 >= rs2;              break;
            }
            pc_n = take ? target : pc_p4;
            break;
        }
        case OP_LOAD: {
            u32 addr = reg[insn.i.rs1] + signext_iimm(insn);
            __Assert((insn.i.funct3 & 0b11) != 0b11);
            u32 size = 1u << (insn.i.funct3 & 0b11);            // LB/LBU 1, LH/LHU 2, LW 4
            __Assert(addr <= BIN_NBYTES - size && (addr & (size - 1)) == 0);
            u32 v = 0;
            memcpy(&v, memB + addr, size);                      // little-endian host

            switch (insn.i.funct3) {
            default:            __Trap_and_print("unknown load funct3");
            case FUNCT3_LB:     v = (u32)(i8)v; break;
            case FUNCT3_LH:     v = (u32)(i16)v;break;
            case FUNCT3_LW:                     break;
            case FUNCT3_LBU:                    break;
            case FUNCT3_LHU:                    break;
            }
            reg[insn.i.rd] = v;
            break;
        }
        case OP_STORE: {
            u32 v = reg[insn.s.rs2];
            u32 addr = reg[insn.s.rs1] + signext_simm(insn);
            __Assert(insn.s.funct3 <= FUNCT3_SW);
            u32 size = 1u << insn.s.funct3;                     // SB 1, SH 2, SW 4
            __Assert(addr <= BIN_NBYTES - size && (addr & (size - 1)) == 0);
            memcpy(memB + addr, &v, size);
            break;
        }
        case OP_IMM: {
            u32 imm = signext_iimm(insn);
            u32 rs1 = reg[insn.i.rs1];
            u32 shamt = (insn.raw >> 20) & 0b11111;
            u32 v;
            switch (insn.i.funct3) {
            default:            __Trap_and_print("unknown imm funct3");
            case FUNCT3_ADDI: v = rs1 + imm;                break;
            case FUNCT3_SLTI: v = ((i32)rs1) < ((i32)imm);  break;
            case FUNCT3_SLTIU:v = rs1 < imm;                break;
            case FUNCT3_XORI: v = rs1 ^ imm;                break;
            case FUNCT3_ORI:  v = rs1 | imm;                break;
            case FUNCT3_ANDI: v = rs1 & imm;                break;
            case FUNCT3_SLLI: v = rs1 << shamt;             break;
            case FUNCT3_SRLI_OR_SRAI:
                v = qry(insn, 30)
            ?   ((i32)rs1)  >> shamt    // SRAI
            :   rs1         >> shamt;   // SRLI
                break;
            }
            reg[insn.i.rd] = v;
            break;
        }
        case OP_R: {
            u32 rs1 = reg[insn.r.rs1];
            u32 rs2 = reg[insn.r.rs2];
            u32 shamt = rs2 & 0b11111;
            u32 v;
            switch (insn.r.funct7) {
            default:
                __Trap_and_print("unknown OP funct7");
                break;
            case 0x00:
            case 0x20:
                switch (insn.r.funct3) {
                case FUNCT3_ADD_OR_SUB: v = qry(insn, 30) ? rs1 - rs2 : rs1 + rs2;                  break;
                case FUNCT3_SLL:        v = rs1 << shamt;                                           break;
                case FUNCT3_SLT:        v = (i32)rs1 < (i32)rs2;                                    break;
                case FUNCT3_SLTU:       v = rs1 < rs2;                                              break;
                case FUNCT3_XOR:        v = rs1 ^ rs2;                                              break;
                case FUNCT3_SRL_OR_SRA: v = qry(insn, 30) ? (u32)((i32)rs1 >> shamt) : rs1 >> shamt;break;
                case FUNCT3_OR:         v = rs1 | rs2;                                              break;
                case FUNCT3_AND:        v = rs1 & rs2;                                              break;
                }
                break;
            case 0x01:                          // M extension
                switch (insn.r.funct3) {
                default:            __Trap_and_print("div/rem not supported");                      break;
                case FUNCT3_MUL:    v = rs1 * rs2;                                                  break; // 000
                case FUNCT3_MULH:   v = (u32)((u64)((i64)(i32)rs1 * (i64)(i32)rs2) >> 32);          break; // 001
                case FUNCT3_MULHSU: v = (u32)((u64)((i64)(i32)rs1 * (i64)rs2) >> 32);               break; // 010
                case FUNCT3_MULHU:  v = (u32)(((u64)rs1 * rs2) >> 32);                              break; // 011
                }
                break;
            }
            reg[insn.r.rd] = v;
            break;
        }
        case OP_FENCE:
            __Trap_and_print("todo: OP_FENCE");
            break;
        case OP_SYSTEM:
            if (insn.raw == WFI)    halt = 1;
            else                    __Trap_and_print("unknown SYSTEM insn");
            // Note: we ignore CSRRW, CSRRS, CSRRC. Although default p3 decode handles these, they don't do anything.
            break;
        }

        reg[0] = 0;
        pc = pc_n;

        if (halt)
            break;
    }

    printf("yo! %llu\n", ninsns);

    // do {

    // } while (ninsns++ < MAX_NINSNS)



    // fread()

}