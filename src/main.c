
/*
@Todo:
- add script-callable procedures to:
1. elf -> branch_trace (and write out to disk)
2. accept branch_trace(s) and generate aggregate prediction metrics
- are strongly biased not-taken (or taken; biased either way) conditional branches not added to global history in practice?
if so how to support this? (e.g. add branch only when it is taken the first time or something)
BTB track "strong" bias for conditional branches?
- implement region-based BTB: prefer AMD's multi-region allocation design <with 2 branch slots per 64B region> over
Samsung's overflow design... unsure (review Claude convo "Locating EECS 470 Verilog library"). An rBTB with region_size = 1 word
reduces to an iBTB.
- implement (u)FTB
- implement optimizations from "Branch Target Buffer Organizations", e.g. "pulling targets into predecessor blocks"
- Claude asserted that the direction predictor's organization (review Claude convo "Locating EECS 470 Verilog library")
need not be tied to that of the BTB (e.g. if BTB is region-based, the direction predictor entry could be a different
granularity than a region.) Vaguely remember that the direction predictor can be indexed by region, and all branches in
that region (including overflow branches allocated in chained regions) compete for fixed DP slots in the entry... unsure
- #define link GH_LEN (avoid 64 magic number); support longer GH (e.g. 128 bits)?
- we can factor out bimodal/sc_table for gshare and tage (but I don't like unused nflushes field etc.)

- For cache, we can assume the rest of the core has perfect throughput, and we batch stores/loads in their respective cycle windows
(of superscalar width). Then do cycle level simulation on the cache.
It can be memory unit model instead too, with SQ/LQ, non-blockingness, prefetching, main memory, both cache types
- Implement NRU <and other cheaper aging policies> BTB (and compare against LRU BTB)


Non-bullshit takes:
- indexing by basic block
- N-block ahead-pipelining to (either or both)
    - 1. [DONE] improve clock frequency (can get rid of next-line predictor, NLP)
    - 2. predict multiple taken blocks per cycle
    - References
        - Seznec 1996 original
        - ahead-pipelining recovery with checkpointed state:
            - Seznec 2003 (section 4.3)
            - Cai 2025 (section 5.4)

- tage-sc
    
- loop predictor
    - References:
        - Sherwood 2000 (original)
        - Seznec 2015 (IMLI)
        - Seznec 2024, cookbook (global history-only IMLI; more convenient!)
        - gem5 source: https://gem5.googlesource.com/public/gem5/+/0a36956261c67d61def90e1aefeb6c46568ff167/src/cpu/pred/ltage.cc

- data-dependent conditional branch correction:
    - in BTB, each conditional branch stores rs1i, rs2i, and usefulness counters
    - for each conditional branch, BPU reads rs1 and rs2 from a stale copy of the architectural RF (indexed by arch reg unlike PRF)
        - "staleness" (i.e. cycle lag) varies: post-retire RF > post-complete RF > immediate (0 cycles; not buildable)
        - in your model make sure to vary cycle lag in a realistic range
    - lookup index := hash(pc, rs1, rs2) into a tagged table
    (@Note: drop either register if not informative; control dynamically with usefulness counter per pattern: both, rs1 only, rs2 only)
    - override TAGE conditional on "prefer correction to TAGE" usefulness counter
    - also compare against control indexed by hash(pc) only to see how much the registers contribute
    Amendments 1:
    - implement as a voter in TAGE-SC(-L)'s statistical corrector
    - roughly, we should expect it to only care–– per source register––about the pc of the last-writing instruction;
    ignore unless the last-writer is what this predictor expects?
    Amendments 2:
    - use (sub-block + branch slot distance) or ROB index or some other exact distance to last writer. If the last writer
    distance is sufficiently large, it can be safe to *literally just compute the branch in the BPU*).
    (RUNLTS, CBP2025: decode tags a register with its newest writer's ROB index, and only that writer's completion makes the entry valid)
        -> similar principle for indirect-target prediction
    - trace_info can track the trace-instruction distance from a conditional branch and its last writer(s)
    - probe even further ahead (track last writers to last writers) to improve chances of being early enough + learn
    a function/statistical correction on those early registers
- Seznec's code: https://team.inria.fr/pacap/members/andre-seznec/branch-prediction-research/#PredictorCodes

- Seznec 2011, "4.1 Reducing the Number of Accesses on the Branch Predictor" : for eliminating/mitigating retire-time BPU update reads

- per-thread history replay for DSE

- n-ahead, bb-based simple predictors (e.g. gshare, bimodal) could be cheaper than TAGE

- sub-classify branches in trace further (e.g. looped, random) so we can optimize for flushes
- mark unpaired returns in the BTB as "dont trust hint_ret bit"

- probe information-theoretic limits of branch prediction accuracy on given trace. e.g. for given input bits (global history,
path history, local history, stale register value etc. etc. even other niche state in the CPU), what's the optimal boolean
function that can be learned? history compression (e.g. how optimal is TAGE at this?)? c.f. Lz compression?

- learn filters to squash out global history noise (e.g. some prior branches don't matter for predicting this branch)

- Collect all sub block traces before the replay loop
- Branch classification: indirect branches whose targets never changed (even if it wasnt a pure jump). Unpaired returns. Etc.
- Belady cache prefetch to determine best case throughput for given memory throughput, memory latency, and cache size
Isn't this a register allocation problem (use Chaitin-Briggs?)? (e.g. DWs are "registers") DWs in a set compete for way "registers".
DP solution? (take inspiration from your Fengshui rewrite's branch and bound)
- full DW stores are absorbed in SQ->LQ forwarding (within some latency window) assuming the referenced DW is not used
any time in the near future, so the DW need not be fetched from memory at all. Or more generally, if the load fits inside
the data-value written by the store.
- Load/store address prediction. Stable/highly predictable addresses rename to registers to allow forwarding.
- track cache working sets across N sub-block time windows maybe. Load balance memory operations across windows to avoid stall
during busy windows (including preemptive eviction of non-working elements). At cache capacity, the working set contents can't
change too fast within a time interval (track the deltas) due to memory throuhgput. Prefetcher that predicts future working set deltas?
- prefetcher is basically super deeply "ahead pipelined" predictor (memory latency is like ahead delay)


@Todo (engineering):
- heed prediction abstraction (and other refactors) from convo "Tage refactor optimization opportunities"
struct bb_tage_vote {u64 ci; pc_t end_pcw; b8 take; b8 weak;};
struct bb_tage_pred {struct bb_tage_vote provider, alt, hcpred, pred; b8 is_provider_na;};
- add sc to bb_tage for completeness (if you care)

@Cheese:
- oracle "predictors": load an oracle script for BPU, prefetcher (with offline working set analysis to compute the perfect schedule),
and memory dependence predictor per known course workload.  The script is losslessly compressed (and decompressed before reading).
Then each oracle "predictor" just walks the script. Maybe an FSM detects the course program by the minimum identifiable
prefix instruction length and loads the correct state from a reset state database. For unknown programs (first branch mispredict
identifies the program as unknown), which includes hidden test programs, the default predictors are used (which train unconditionally).
This is not to be confused with directly pre-loading the program which is forbidden for obvious reasons.

@Todo:
Some general strategies
1. restriction (64KB address range, only a few RV32 instructions) allows for aggressive specialization
2. "-O0" compilation of test programs disables most compiler optimizations, allowing the CPU to cosplay as an optimizing compiler

- stack pointer engine that also does memory -> register renaming (see AMD's design; s0-relative renames)
- performing immediate adds in the renamer
- Apple's load value prediction + load address prediction
- memory dependence speculation
- Stable-load elimination (Constable, ETH Zürich and Intel)
- dynamic hammock predication: for a hard-to-predict branch that skips over a short code run, execute the run
unconditionally (and conditionally suppress its output) to avoid mispredict penalty
- switch TAGE tagged tables to Seznec's designs + write more hard test programs to expose BP differences
- memory renaming
- estimate upperbound to ILP (from program's intrinsic serial dependence)
- compress icache/dcache contents
    1. on icache fill, re-encode common RV32 instructions into a private 16-bit format and leave the rest as raw 32-bit;
    effective x2 to icache capacity; modify the decoder to operate on 16-bit format (and the raw 32-bit insns)
    2. compress value bits
        e.g. since memory is 64KB, every pointer fits in 16 bits
        e.g. most alexnet's inputs and weights are between -5 and 10, which fit in 5 signed bits
    3. online Huffman coding. Or use a codebook trained offline and hardwired ROM, over instruction fields.
- early-exit multiply
- strength reudction: e.g. weaken power of 2 multiplies to bit-shifts
- abuse register file as a stack cache; keep stack slots in physical registers after their stores commit,
leaving the 256 B dcache for arrays and globals.
- Free writebacks. mem.sv performs a store even when it returns tag 0. At 5 ns, 15 tags leave about 6 of every 21 command slots unusable
for loads, and stores sent in those slots still land. This is a testbench bug rather than a design idea, so it is the least defensible under the rules.
- approximate Belady by looking ahead in FTQ; evict lines with no pending references
- The renamer as an optimizing compiler. Key a table on (op, source physical registers, immediate) and reuse the existing destination on a hit.
With memory renaming, this gives CSE and loop-invariant motion in hardware.
    - On a repeat iteration of that convolution loop, I count about 20 of 118 instructions producing a new value, and 2 real loads instead of 47.
    - You could then widen only fetch, rename and retire.
    - Real compilers leave little of this redundancy. The prior art is register integration (Roth and Sohi, 2000).
- A zero-range register (not modelled). One base/limit pair could represent the 40 KB that matrix_mult_rec clears, without writing it to memory.
The testbench would have to read it at halt, as it already must for dirty cache lines.

*/

#define ARENA_IMPLEMENTATION
#define DS_IMPLEMENTATION
#include "ds.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

struct array {
    void    *start;
    u64     len;
};
#define carray_len(carray)          (sizeof((carray))/sizeof(*(carray)))
#define array_from_carray(carray)   ((struct array) {.start=(carray), .len=carray_len((carray))})

// experimental: assumptions
#define static_assumption(name, cond)   \
    enum { name = !!(cond) };           \
    _Static_assert(name, #name ": " #cond)
#define unchecked_assumption(name) enum {name = 1}

// #define DEBUG
#ifdef DEBUG
// in case you want dynamic checking of the predicate
#define relies_on(...) do {                                         \
        const int conds_[] = {__VA_ARGS__};                         \
        for (u64 i_ = 0; i_ < sizeof(conds_)/sizeof(*conds_); ++i_) \
            __Assert(conds_[i_]);                                   \
    } while (0)
#else
#define relies_on(...) ((void)sizeof((int[]){__VA_ARGS__}))
#endif

static_assumption(HOST_IS_LITTLE_ENDIAN, __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);
static inline b8 mask_fits_u64(u64 nbits) {return nbits <= 64;}
static inline b8 idx_nbits_ge6(u64 nbits) {return nbits >= 6;}

// #define DW_NBYTES       8       // double word (= u64)
#define waddr_from_baddr(b)     ((b) >> 2) // word address from byte address
#define dwaddr_from_baddr(b)    ((b) >> 3) // double-word address from byte address
#define dwaddr_from_waddr(b)    ((b) >> 1) // double-word address from word address
#define baddr_from_waddr(w)     ((w) << 2)

#define BIN_NBYTES      0x10000 // 65536 B
#define BIN_NWORDS      (waddr_from_baddr(BIN_NBYTES))
#define BIN_NDWORDS     (dwaddr_from_baddr(BIN_NBYTES))
_Static_assert(BIN_NBYTES && is_pow2(BIN_NBYTES) && !(BIN_NBYTES & 0b111)); // non-zero, pow2, and double-word aligned
_Static_assert(BIN_NWORDS); // non-zero
_Static_assert(BIN_NDWORDS);// non-zero
#define NREGS           32
#define PC_NBITS        (__builtin_ctzll(BIN_NBYTES))
#define PCW_NBITS       (__builtin_ctzll(BIN_NWORDS))

typedef u16 tag_t;          // width of this type has no relation to pc
typedef u16 pc_t;           // byte address
typedef u32 pc_overflow_t;  // byte address
#define TAG_STORAGE_NBITS   (8*sizeof(tag_t))
#define PC_STORAGE_NBITS    (8*sizeof(pc_t))
#define PC_STORAGE_MAX      ((u64) ((pc_t)(~0ull)))
_Static_assert(!(PC_STORAGE_NBITS <  PC_NBITS),     "pc type too small bro");
_Static_assert(!(PC_STORAGE_NBITS >= (2*PC_NBITS)), "pc type too big bro stop wasting memory");
_Static_assert(sizeof(pc_t) < sizeof(pc_overflow_t),"pc overflow type too small bro");

// #define mask_from_nbits(n)  ((1ull<<(n))-1)         // valid on [0, 63]
// #define mask_from_nbits(n)  (~0ull >> (64 - (n)))   // valid on [1, 64]
// #define mask_from_nbits_full(n)  ((n) == 0 ? 0ull : mask_from_nbits((n)))  // valid on full range: [0, 64]
#define mask_from_nbits(n)  (-(u64)((n) != 0) >> (-(n) & 63))  // valid on full range: [0, 64]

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

enum store_funct3 : u8 {
    FUNCT3_SB   = 0b000,
    FUNCT3_SH   = 0b001,
    FUNCT3_SW   = 0b010
};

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

struct cpu {
    pc_t pc;
    u32 reg[NREGS];
    u8 *mem;

    b8 halt;
    u64 ninsns;

    u64 reg_origin_insn_id[NREGS]; // @Todo: should track origin through copies (mv, stores->loads)
    u64 *mem_origin_insn_id;
};

struct branch_info {
    pc_t pcw;       // instructions are word-aligned (in base risc-v)
    pc_t targetw;   // ""

    u8 take     : 1;
    u8 cond     : 1;
    u8 jalr     : 1;
    u8 hint_ret : 1;
    u8 hint_call: 1;
    // hints are from riscv-unprivileged manual, 2.5.1
    // both hints are active iff (is_rd && is_rs1 && !eq) --> pop, then push
};

// cpu info export
struct insn_info {
    u64 insn_id;// see above for sentinels
    pc_t pcw;   // instructions are word-aligned (in base risc-v)

    b8 is_branch;
    struct insn_info_branch {
        pc_t targetw;

        u8 take     : 1;
        u8 cond     : 1;
        u8 jalr     : 1;
        u8 hint_ret : 1;
        u8 hint_call: 1;
        // hints are from riscv-unprivileged manual, 2.5.1
        // both hints are active iff (is_rd && is_rs1 && !eq) --> pop, then push
    } branch;

    u8 rs1i; u64 rs1_origin_insn_id;
    u8 rs2i; u64 rs2_origin_insn_id;
};

// @Todo: record how often the exit changes from a sub-block
struct trace_info {
    u64 first_exec_insn_id;
    u64 nexecs;

    b8 is_branch;
    struct {
        u8 cond     : 1;
        u8 jalr     : 1;
        u8 hint_ret : 1;
        u8 hint_call: 1;
        u8 taken_targetw_ever_changed : 1;

        u64 first_take_idx; // into branch_trace.b_infos; valid iff ntakes > 0
        pc_t first_taken_targetw;
        u64 ntakes;         // 0 means never taken

        // u64 src_last_changer_min_distance_ninsns;
        //     // e.g. if and only if the branch at pc 4 is not taken *at least once*, the "min distance last writer" of pc 12's
        //     // source r2 is pc 8, else pc 0
        //     // pc  |  insn
        //     //  0  |  r2 <- 1;
        //     //  4  |  beq ..., dst
        //     //  8  |  r2 <- 2;
        //     // 12  |  dst: r3 <- r1 + r2;
        //     //
        //     // A writer is a "changer" if (this is instruction-specific) its write to the register affected anything
        //     // in the execution of the current instruction (e.g write the same value as last time)
    } branch;
};

struct basic_block_trace {
    struct basic_block *bbs;
    u64 nbbs;
};

// @Note: origin rules were generated by Claude, testing each candidate rule against a few hundred sample register values
// and discarding a rule if a cex was found. The decoder can implement this logic to, among other things (?), squash
// moves in the renamer. @Todo: Audit/replicate, if care.
// - register operations:   each rule is encoded as {funct7, funct3, register_pattern (see below)}
//      meaningful register patterns (only 1 to 4 are viable, since 5 doesn't guarantee anything about the output value
//      <if it did it would be a useless instruction>):
//          rs1     rs2
//      1   x0      x0
//      2   x0      not x0
//      3   not x0  x0
//      4   rs      rs      (same non x0 register)
//      5   not x0  not x0  (different non x0 registers)
// - immediate operations:  each rule is encoded as {funct3, immediate (all 4096 of them), rs1 = x0?}

#define INSN_ID_IMAGE       0ull    // values come from .bin                        (sentinel instruction that created the bin somehow)
#define INSN_ID_CONSTANT    1ull    // value known at decode (e.g. x0, li, ...)     (sentinel instruction that created all constants we care about somehow)
#define INSN_ID_FIRST       2ull    // first executed instruction
// @Fixme: at least one sentinel (preferrably 0-valued to match arena default) is necessary so we can distinguish
// a real instruction origin from no origin, but it's unclear if we need to distinguish image and constant.

// @Design: Tracking origins:
// Given storage elements (memory segment or register) x, y, z, and instruction I := x <- op(y, z), I is a move iff the origin of
// x is equal to that of y, or is equal to that of z, or x is a constant, or x is pristine memory bin/image. Any load or store is a move.
// Any ALU instruction that isn't ORIGIN_SELF (as defined below) is a move. Any move sets the output element's origin to INSN_ID_IMAGE,
// INSN_ID_CONSTANT, rs1's origin, or rs2's origin. Any non-move sets the origin to itself.
//
// The smallest addressable storage size is 1 byte, so perfect origin tracking requires byte-granularity origin.
// For simplicity, we track register origin at word-granularity (1 origin per register). This means that a load counts as a move
// iff all of the bytes it reads come from the same origin; else the load sets the register origin to itself. This is a
// pessimistic approximation that may undercount the number of true moves in an execution, but this undercount seems negligible
// in practice (@Todo: confirm).
// >> begin slop >>
static u64 alu_origin(const struct cpu *cpu, struct insn insn, u64 insn_id)
{
    enum origin_rule : u8 {
        ORIGIN_SELF,
        ORIGIN_RS1, // the output is logically a move from rs1
        ORIGIN_RS2, // "                              from rs2
        ORIGIN_CONSTANT
    }; // ORIGIN_SELF = 0, so unlisted entries mean "new value"

    enum src_pattern : u8 {
        SRC_X0_X0,      // x0, x0           | x0, any immediate
        SRC_X0_RS,      // x0, rs
        SRC_RS_X0,      // rs, x0           | rs, 0
        SRC_RS_RS,      // rs, rs
        SRC_RS1_RS2,    // rs1, rs2         | rs, any other immediate
        SRC_RS_NEG1,    //                  | rs, -1
        NSRC_PATTERNS
    };

    #define SELF  ORIGIN_SELF
    #define RS1   ORIGIN_RS1
    #define RS2   ORIGIN_RS2
    #define CONST ORIGIN_CONSTANT
    // [funct7: 0x00 (and all OP_IMM), 0x20, 0x01][funct3][pattern]
    static const u8 origin_rules[3][8][NSRC_PATTERNS] = {
        [0] = {                //  x0,x0  x0,rs  rs,x0  rs,rs  rs1,rs2  rs,-1
            [FUNCT3_ADD_OR_SUB] = {CONST, RS2,   RS1,   SELF,  SELF,    SELF },
            [FUNCT3_SLL]        = {CONST, CONST, RS1,   SELF,  SELF,    SELF },
            [FUNCT3_SLT]        = {CONST, SELF,  SELF,  CONST, SELF,    SELF },
            [FUNCT3_SLTU]       = {CONST, SELF,  CONST, CONST, SELF,    SELF },
            [FUNCT3_XOR]        = {CONST, RS2,   RS1,   CONST, SELF,    SELF },
            [FUNCT3_SRL_OR_SRA] = {CONST, CONST, RS1,   SELF,  SELF,    SELF },
            [FUNCT3_OR]         = {CONST, RS2,   RS1,   RS1,   SELF,    CONST},
            [FUNCT3_AND]        = {CONST, CONST, CONST, RS1,   SELF,    RS1  },
        },
        [1] = {
            [FUNCT3_ADD_OR_SUB] = {CONST, SELF,  RS1,   CONST, SELF}, // sub
            [FUNCT3_SRL_OR_SRA] = {CONST, CONST, RS1,   SELF,  SELF}, // sra
        },
        [2] = {
            [FUNCT3_MUL ... FUNCT3_MULHU] = {CONST, CONST, CONST, SELF, SELF},
        },
    };
    #undef SELF
    #undef RS1
    #undef RS2
    #undef CONST

    const u8 funct3 = insn.r.funct3;
    const u8 rs1i   = insn.r.rs1;
    const u8 rs2i   = insn.r.rs2;
    u8 op, pattern;

    if (insn.opcode == OP_IMM) {
        const b8 is_shift   = funct3 == FUNCT3_SLLI || funct3 == FUNCT3_SRLI_OR_SRAI;
        const u32 imm       = is_shift ? rs2i : signext_iimm(insn); // shamt sits in the rs2 field
        op      = 0;
        pattern =   rs1i == 0   ? SRC_X0_X0     :
                    imm  == 0   ? SRC_RS_X0     :
                    imm  == ~0u ? SRC_RS_NEG1   : SRC_RS1_RS2;
    } else {
        op      = ((insn.r.funct7 & 1) << 1) | (insn.r.funct7 >> 5);
        pattern =   rs1i == 0   ? (rs2i == 0 ? SRC_X0_X0 : SRC_X0_RS)   :
                    rs2i == 0   ? SRC_RS_X0                             :
                    rs1i == rs2i? SRC_RS_RS                             : SRC_RS1_RS2;
    }

    switch (origin_rules[op][funct3][pattern]) {
    case ORIGIN_RS1:        return cpu->reg_origin_insn_id[rs1i];
    case ORIGIN_RS2:        return cpu->reg_origin_insn_id[rs2i];
    case ORIGIN_CONSTANT:   return INSN_ID_CONSTANT;
    default:                return insn_id;
    }
}
// << end slop <<

void step(struct cpu *cpu, struct insn_info *insn_info)
{
    #define is_link(reg)    ((reg) == 1 || (reg) == 5)
    #define is_valid_pc(pc) (!((pc) & 0b11) && ((pc) < BIN_NBYTES)) // check word-aligned and within range

    u32 *reg= cpu->reg;
    u8 *mem = cpu->mem;
    struct insn insn = (struct insn){.raw = ((u32 *)mem)[waddr_from_baddr(cpu->pc)]};
    *insn_info  = (struct insn_info) { // @Note: implicit 0-clear of unmentioned fields
        .insn_id= cpu->ninsns + INSN_ID_FIRST,
        .pcw    = waddr_from_baddr(cpu->pc)
    };

    #define write_reg(rd, v, origin) \
    do { \
        cpu->reg_origin_insn_id[(rd)] = (origin); \
        cpu->reg[(rd)] = (v); \
    } while (0)
    #define read_rs1(r) (insn_info->rs1i = (r), insn_info->rs1_origin_insn_id = cpu->reg_origin_insn_id[(r)], cpu->reg[(r)])
    #define read_rs2(r) (insn_info->rs2i = (r), insn_info->rs2_origin_insn_id = cpu->reg_origin_insn_id[(r)], cpu->reg[(r)])

    const pc_overflow_t pc_p4 = cpu->pc + 4;
    pc_overflow_t pc_n = pc_p4;
    switch (insn.opcode) {
    default:        __Trap_and_print("unknown opcode");
    case OP_LUI:    write_reg(insn.u.rd, signext_uimm(insn), INSN_ID_CONSTANT);             break;
    case OP_AUIPC:  write_reg(insn.u.rd, cpu->pc + signext_uimm(insn), INSN_ID_CONSTANT);   break;
    case OP_JAL: {
        u8 rdi = insn.i.rd;

        pc_n = cpu->pc + signext_jimm(insn);
        write_reg(rdi, pc_p4, INSN_ID_CONSTANT);

        insn_info->is_branch= 1;
        insn_info->branch   = (struct insn_info_branch) {
            .targetw    = waddr_from_baddr(pc_n),
            .cond       = 0,
            .take       = 1,
            .jalr       = 0,
            .hint_call  = is_link(rdi)
        };
        break;
    }
    case OP_JALR: {
        u8 rdi  = insn.i.rd;
        u8 rs1i = insn.i.rs1;

        pc_n = (read_rs1(rs1i) + signext_iimm(insn)) & ~1;
        write_reg(rdi, pc_p4, INSN_ID_CONSTANT);

        b8 is_rdi   = is_link(rdi);
        b8 is_rs1i  = is_link(rs1i);
        b8 eq       = rdi == rs1i;
        insn_info->is_branch= 1;
        insn_info->branch   = (struct insn_info_branch) {
            .targetw    = waddr_from_baddr(pc_n),
            .cond       = 0,
            .take       = 1,
            .jalr       = 1,
            .hint_ret   = (!is_rdi &&  is_rs1i) || (is_rdi && is_rs1i && !eq),
            .hint_call  = (is_rdi  && !is_rs1i) || (is_rdi && is_rs1i)
        };
        break;
    }
    case OP_BRANCH: {
        u32 target = cpu->pc + signext_bimm(insn);
        u32 rs1 = read_rs1(insn.b.rs1);
        u32 rs2 = read_rs2(insn.b.rs2);
        b8 take;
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
        __Assert(is_valid_pc(target));

        insn_info->is_branch= 1;
        insn_info->branch   = (struct insn_info_branch) {
            .targetw= waddr_from_baddr(target),
            .cond   = 1,
            .take   = take
        };
        break;
    }
    case OP_LOAD: {
        u32 addr = read_rs1(insn.i.rs1) + signext_iimm(insn);
        __Assert((insn.i.funct3 & 0b11) != 0b11);
        u32 size = 1u << (insn.i.funct3 & 0b11); // LB/LBU 1, LH/LHU 2, LW 4
        __Assert(addr <= BIN_NBYTES - size && (addr & (size - 1)) == 0);
        u32 v = 0;
        memcpy(&v, mem + addr, size); relies_on(HOST_IS_LITTLE_ENDIAN);

        switch (insn.i.funct3) {
        default:            __Trap_and_print("unknown load funct3");
        case FUNCT3_LB:     v = (u32)(i8)v; break;
        case FUNCT3_LH:     v = (u32)(i16)v;break;
        case FUNCT3_LW:                     break;
        case FUNCT3_LBU:                    break;
        case FUNCT3_LHU:                    break;
        }

        u64 origin = cpu->mem_origin_insn_id[addr]; // inherit, unless the bytes have different origins
        for (u64 off = 1; off < size; ++off)
            if (cpu->mem_origin_insn_id[addr + off] != origin)
                origin = insn_info->insn_id;
        write_reg(insn.i.rd, v, origin);
        break;
    }
    case OP_STORE: {
        u32 v = read_rs2(insn.s.rs2);
        u32 addr = read_rs1(insn.s.rs1) + signext_simm(insn);
        __Assert(insn.s.funct3 <= FUNCT3_SW);
        u32 size = 1u << insn.s.funct3; // SB 1, SH 2, SW 4
        __Assert(addr <= BIN_NBYTES - size && (addr & (size - 1)) == 0);
        memcpy(mem + addr, &v, size); relies_on(HOST_IS_LITTLE_ENDIAN);

        for (u64 off = 0; off < size; ++off)
            cpu->mem_origin_insn_id[addr + off] = cpu->reg_origin_insn_id[insn.s.rs2];
        break;
    }
    case OP_IMM: {
        u32 imm = signext_iimm(insn);
        u32 rs1 = read_rs1(insn.i.rs1);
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

        write_reg(insn.i.rd, v, alu_origin(cpu, insn, insn_info->insn_id));
        break;
    }
    case OP_R: {
        u32 rs1 = read_rs1(insn.r.rs1);
        u32 rs2 = read_rs2(insn.r.rs2);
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

        write_reg(insn.r.rd, v, alu_origin(cpu, insn, insn_info->insn_id));
        break;
    }
    case OP_FENCE:
        __Trap_and_print("todo: OP_FENCE");
        break;
    case OP_SYSTEM:
        if (insn.raw == WFI)    cpu->halt = 1;
        else                    __Trap_and_print("unknown SYSTEM insn");
        // Note: we ignore CSRRW, CSRRS, CSRRC. Although default p3 decode handles these, they don't do anything.
        break;
    }

    reg[0] = 0;
    cpu->reg_origin_insn_id[0] = INSN_ID_CONSTANT;
    __Assert(is_valid_pc(pc_n));
    cpu->pc = (pc_t)pc_n;
    ++cpu->ninsns;

    #undef is_link
    #undef is_valid_pc
    #undef write_reg
    #undef read_rs1
    #undef read_rs2
}


// struct region_btb {
//     // parameters
//     const u64 nsets; // must be power of 2
//     const u64 reg_nwords; // must be power of 2
//     const u64 nslots;// branch slots per region
//     const u64 nways; // per set (i.e. set associativity)
//     // @Note: we don't bother with tag skimping because PC addr is only 14 bits
//     // u64 cap_nbranches;
//     // u64 assoc;

//     // derived
//     const u64 nset_bits;
//     const u64 ntag_bits;
//     const u64 nreg_bits;

//     // state
//     u64     *vlds;
//     u64     *rus;   // recently used (used to implement NRU)
//     pc_t    *tags;  // full pcw's
//     // u32     *ages;
//     pc_t    *tgts;  // targets
//     u32     cur_age;

//     u64 stats[8];   // indexed by: {take,hit,match}. @Note: match is meaningful iff hit
// };

// struct region_btb region_btb_init(u64 nsets, u64 reg_nwords, u64 nslots, u64 nways)
// {
//     const u64 nset_bits = __builtin_ctzll(nsets);
//     const u64 nreg_bits = __builtin_ctzll(reg_nwords);
//     const u64 ntag_bits = PCW_NBITS - (nset_bits + nreg_bits);
//     __Assert(is_pow2(nsets));
//     __Assert(is_pow2(reg_nwords));
//     __Assert((nset_bits + nreg_bits) <= PCW_NBITS);
//     __Assert(nways  > 0 && nways  <= 64);                   // vlds/rus are u64 bitmaps
//     __Assert(nslots > 0 && nslots <= reg_nwords);           // ur wasting slots bro
//     __Assert((nsets * reg_nwords * nways) <= BIN_NWORDS);   // ur wasting ways bro

//     // const u64 nset_bits = __builtin_ctzll(nsets);
//     // btb.nset_bits = nset_bits;
//     // __Assert(nset_bits <= PCW_NBITS);
//     // const u64 ntag_bits = PCW_NBITS - nset_bits;
//     // btb.ntag_bits = ntag_bits;
//     // printf("garbage: %u\n", ;

//     // set -> region -> slot
//     // const u64 nels = nsets * nways;
//     // __Assert(nways > 0 && nways <= 64);
//     // btb.vlds= arena_push_array(persist, ((u64 *)NULL), nsets);
//     // btb.rus = arena_push_array(persist, ((u64 *)NULL), nsets);
//     // btb.tags= arena_push_array(persist, btb.tags, nels);
//     // btb.tgts= arena_push_array(persist, btb.tgts, nels);

//     // btb.cur_age = 0;
//     // memset(btb.stats, 0, sizeof(btb.stats));

// }

// void region_btb_update(struct region_btb *btb, const struct branch_info *b_info)
// {
//     const pc_t pcw  = b_info->pcw;
//     const pc_t tgtw = b_info->targetw;

//     // target predictors: for now, we assume perfect direction prediction
//     // take |  hit | tgt_match | classification
//     //  1       1        1           take        (good)
//     //  1       1        0           hit_wrong   (bad)
//     //  1       0        -           miss        (bad)
//     //  0       -        -           ntake_right (good)
//     const pc_t set = pcw & mask_from_nbits(btb.nset_bits);
//     const tag_t tag = (pcw >> btb.nset_bits) & mask_from_nbits(btb.ntag_bits);
//     const u64 set_off = set * btb.nways;
//     const u64 way_mask = mask_from_nbits(btb.nways);

//     b8  hit = 0;
//     u64 hit_way;
//     b8  any_nvld = 0;
//     u64 nvld_way;// consulted only when any_nvld
//     u64 lru_way; // ""
//     u64 nru_way; // ""
//     {
//         const u64 set_vlds = btb.vlds[set];
//         const u64 set_nvlds = (~set_vlds) & way_mask;
//         any_nvld = !!set_nvlds;
//         nvld_way = __builtin_ctzll(set_nvlds);

//         u32 lru_age_so_far = UINT32_MAX;
//         for (u64 w = 0; w < btb.nways; ++w) {
//             const u64 flat_w = set_off + w;
//             const u64 way_age= btb.ages[flat_w];
//             if (way_age < lru_age_so_far) {
//                 lru_age_so_far = way_age;
//                 lru_way = w;
//             }

//             if (((set_vlds >> w) & 1) && (btb.tags[flat_w] == tag)) {
//                 hit     = 1;
//                 hit_way = w;
//             }
//         }

//         // with 1 way, its bit is always set after the first fill, so there is no 0 bit to find
//         nru_way = btb.nways == 1 ? 0 : __builtin_ctzll((~btb.rus[set]) & way_mask);
//     }

//     // assume perfect RAS (need hit in BTB to determine if branch is a return)
//     const b8 match  = hit && (b_info->hint_ret || tgtw == btb.tgts[set_off + hit_way]);
//     ++btb.stats[b_info->take<<2 | hit<<1 | match];

//     if (!hit && b_info->take) // allocate only on take
//         // hit_way = any_nvld ? nvld_way : lru_way;
//         hit_way = any_nvld ? nvld_way : nru_way;
    
//     if (hit || b_info->take) {
//         const u64 flat_hit_way = set_off + hit_way;
//         btb.vlds[set] |= 1ull << hit_way;
//         btb.rus[set] |= 1ull << hit_way;
//         if (btb.rus[set] == way_mask)
//             btb.rus[set] = 1ull << hit_way;

//         btb.tags[flat_hit_way] = tag;
//         __Assert(btb.cur_age < UINT32_MAX);
//             // @Todo: age counter breaks when it overflows (after around 4 billion accesses), so we must
//             // invalidate the cache (the ensuing compulsory misses will be a negligible proportion) but traces
//             // are too short to warrant this measure
//         btb.ages[flat_hit_way] = btb.cur_age++;
//         btb.tgts[flat_hit_way] = tgtw;
//     }

// }


// given array of u64 windows, each packing 32 2-bit elements,
// 1. *_win_* := index of window containing element i
// 1. *_off_* := bit offset of element i within that window [0, 62]
#define LOG2_NSCs_PER_U64   5
// #define NSCs_PER_U64        (1<<LOG2_NSCs_PER_U64)
#define u64_sc_win(i)       ((i) >> LOG2_NSCs_PER_U64)
#define u64_sc_off(i)       (((i) & mask_from_nbits(LOG2_NSCs_PER_U64)) << 1)
#define U64_SC_WIN_DEFAULT  0xAAAAAAAAAAAAAAAA // each sc is initialized to 2 (weakly taken)
// #define U64_SC_WIN_DEFAULT  UINT64_MAX

static inline u8 sc_get(u64 *wins, u64 i)
{
    return (wins[u64_sc_win(i)] >> u64_sc_off(i)) & 0b11;
}

static inline void sc_update(u64 *wins, u64 i, u8 sc_n)
{
    u64 win = u64_sc_win(i);
    u64 off = u64_sc_off(i);
    wins[win] &= ~(0b11ull   << off);
    wins[win] |= ((u64)sc_n) << off;
}

// n-bit saturating counter
#define scn_take(sc, n)         (((sc) >> ((n) - 1)) & 1)
#define scn_next(sc, n, take)   ((take) ? (sc) + ((sc) != mask_from_nbits(n)) : (sc) - ((sc) != 0))

#define sscn_max(n)             ((i64)mask_from_nbits((n) - 1))
#define sscn_min(n)             (-sscn_max(n) - 1)
#define sscn_take(sc)           ((sc) >= 0)
#define sscn_next(sc, n, take)  ((take) ? (sc) + ((sc) != sscn_max(n)) : (sc) - ((sc) != sscn_min(n)))

enum : u8 {
    SC_SN   = 0,
    SC_WN   = 1,
    SC_WT   = 2,
    SC_ST   = 3,

    SC3_WN  = 3,
    SC3_WT  = 4
};
#define sc3_weak(sc)            ((sc) == SC3_WN || (sc) == SC3_WT)

// saturating counters indexed by pc bits
struct bimodal {
    // parameters
    u64 pcw_nbits;

    // state
    u64 *scs;
    u64 nflushes;
};

struct gshare {
    // parameters
    u64 fh_len; // length of folded history
    u64 gh_len; // length of gh we want to fold

    // derived
    u64 last; // := (GH_LEN-1) % FH_LEN

    // state
    u64 *scs;
    u64 fhr;
    u64 nflushes;
};

struct btb {
    // parameters
    u64 nsets; // must be power of 2
    u64 nways; // per set (i.e. set associativity)
    // @Note: we don't bother with tag skimping because PC addr is only 14 bits
    // u64 cap_nbranches;
    // u64 assoc;

    // derived
    u64 nset_bits;
    u64 ntag_bits;

    // state
    u64     *vlds;
    u64     *rus;   // recently used (used to implement NRU)
    pc_t    *tags;  // full pcw's
    u32     *ages;
    pc_t    *tgts;  // targets
    u32     cur_age;

    u64 stats[8];   // indexed by: {take,hit,match}. @Note: match is meaningful iff hit
};

struct gshare gshare_init(struct arena *a, u64 fh_len, u64 gh_len)
{
    __Assert(fh_len <= max(PCW_NBITS, gh_len));
    __Assert(gh_len <= 64);

    struct gshare rv = {
        .fh_len = fh_len,
        .gh_len = gh_len,
        .last   = (gh_len-1) % fh_len
    };

    u64 nwins   = 1 << (max(fh_len, LOG2_NSCs_PER_U64)-LOG2_NSCs_PER_U64);
    rv.scs      = arena_push_array(a, rv.scs, nwins);
    for (u64 i = 0; i < nwins; ++i)
        rv.scs[i] = U64_SC_WIN_DEFAULT;
    rv.fhr      = 0;
    rv.nflushes = 0;

    return rv;
}

// last(_index) := (GH_LEN-1) % FH_LEN
static inline u64 update_fh(u64 fhr, u64 fh_len, u64 last, b8 shf_in, b8 shf_out)
{
    u64 rv = fhr ^ ((u64)shf_out << last);
    rv = ((rv << 1) | (rv >> (fh_len - 1))) & mask_from_nbits(fh_len);  // rotate left by 1
    return rv ^ (shf_in & 1);
}

// void gshare_update(struct gshare *g, u64 pcw, u64 ghr, b8 take)
void gshare_update(struct gshare *g, u64 ghr, const struct branch_info *b_info)
{
    u64 pcw = b_info->pcw;
    b8 take = b_info->take;
    if (!b_info->cond)
        goto UPDATE_HISTORY;

    u64 idx = (pcw ^ g->fhr) & mask_from_nbits(g->fh_len);
    u8 sc   = sc_get(g->scs, idx);
    g->nflushes += scn_take(sc, 2) != take;

    sc_update(g->scs, idx, scn_next(sc, 2, take));
UPDATE_HISTORY:;
    b8 shf_out  = (ghr >> (g->gh_len-1)) & 1;
    g->fhr      = update_fh(g->fhr, g->fh_len, g->last, take, shf_out);
}

static inline void update_ghr(u64 *ghr, b8 take)
{
    // global history register, up to 64 branches
    *ghr = (*ghr << 1) | take;
}

// #define USE_SEZNEC_PATH_HISTORY // enable to use Seznec's phr (named "phist" in predictor.h)
static inline void update_phr(u64 *phr, pc_t pcw, pc_t targetw, b8 take)
{
#ifdef USE_SEZNEC_PATH_HISTORY
    *phr= (*phr << 4) ^ pcw ^ (pcw >> 2) ^ (pcw >> 4) ^ targetw ^ (take << 3);
#else
    // my path history register, word bits (pc[2]) of pcs of last 64 branches
    // (works better than even 64-bit Seznec's phr on course workloads for some reason)
    *phr= (*phr << 1) | (pcw & 1);
#endif
}

static inline void update_GH(u64 *GH, pc_t pcw, pc_t targetw, b8 take)
{
    const pc_t next = take ? targetw : pcw + 1;
    *GH = (((*GH << 2) ^ pcw) << 2) ^ next ^ (next >> 4);
}

// @Todo:
// - use the hash function described in "TAGE, ITTAGE 2006" cited [24]
// - DSE on ncomponents and series parameters (e.g. 1: 8-component CBP-TAGE used (5, 9, 15, 25, 44, 76, 130))
// (e.g. 2: when I increased ncomponents 5->7, alexnet mispredicts dropped from 262 to 173)

struct tage_table_md {
    u64 L;
    u64 tag_nbits;
    u64 fi, ft0, ft1;
};

// gem5 TAGEBase::F: fold `size` path bits into W bits, rotated by table number `bank` (bank < W, size <= 2W)
// static inline u64 path_fold(u64 A, u64 size, u64 W, u64 bank)
// {
//     A &= mask_from_nbits(size);
//     u64 A1 = A & mask_from_nbits(W);
//     u64 A2 = A >> W;
//     A2 = ((A2 << bank) & mask_from_nbits(W)) + (A2 >> (W - bank));
//     A  = A1 ^ A2;
//     return ((A << bank) & mask_from_nbits(W)) + (A >> (W - bank));
// }

// path_fold that can fold more than once, unlike above (@Todo: slop need to audit)
static inline u64 path_fold(u64 A, u64 size, u64 W, u64 bank)
{
    A &= mask_from_nbits(size);
    u64 rv = 0;
    for (u64 i = div_rup(size, W); i--;) {      // oldest chunk first
        rv ^= (A >> (i*W)) & mask_from_nbits(W);
        rv  = ((rv << bank) | (rv >> (W - bank))) & mask_from_nbits(W);
    }
    return rv;
}

static void tage_compute_idxs_and_tags(
    pc_t pcw,
    u64 phr,
    u64 path_nbits,
    u64 idx_nbits,
    u64 ncomponents,
    const struct tage_table_md *table_mds,

    u64     *idxs,
    tag_t   *tags
)
{
    // index and tag for every tagged table
    for (u64 ci = 1; ci < ncomponents; ++ci) { // ci := component_index (0 base, t1 first tagged table, ...)
        const struct tage_table_md *ti = &table_mds[ci];
        u64 sh  = (idx_nbits > ci ? idx_nbits - ci : ci - idx_nbits) + 1; // this is just (ll)abs + 1 btw
        u64 path= path_fold(phr, min(4*ti->L, path_nbits), idx_nbits, ci);
        idxs[ci]= (pcw ^ (pcw >> sh) ^ ti->fi ^ path)   & mask_from_nbits(idx_nbits);
        tags[ci]= (pcw ^ ti->ft0 ^ (ti->ft1 << 1))      & mask_from_nbits(ti->tag_nbits);
    }

    // base is indexed by raw pcw and has no tag
    idxs[0] = pcw & mask_from_nbits(idx_nbits);
}

struct tage_entry {
    // shared
    tag_t tag;

    // tagged component
    u16 vld : 1;
    u16 ctr : 3;
    u16 u   : 2;

    // base component
    u16 sc  : 2;
};

struct sc {
    u64 update_threshold;

    // low only
    i8 bias_gen;
    i8 bias_lm[2];
    i8 bias_ap[2];

    // all
    i8 bias_lmap[4];
    i8 *bias_pc;
    i8 *bias_pclmap;    // [4][1<<(sc_idx_nbits-2)]

    // medium or higher
    i8 *ii_bias;

    // full only
    i8 *f_bias;
    i8 *b_bias;
    i8 *i_bias;

    // counters
    u64 TaIMLI;
    u64 BrIMLI;
    u64 FHIST;

    // Needs for computing the "histories" for IMLI and backward/forward histories
    pc_t LastBack;
    pc_t LastBackPC;
    u64 BBHIST;
};

enum : u8 {
    SC_NONE     = 0,
    SC_LOW      = 1,// SC in predictor.h
    SC_MEDIUM   = 2,// SCMEDIUM
    SC_HIGH     = 3 // SCFULL
};

struct tage {
    // parameters
    u64 ntagged_components;
    u64 idx_nbits;
    u64 path_nbits;     // path history bits folded into the index (16 in the 2006 paper)
    u64 u_reset_period; // conditional branches between u-column resets (256K in the 2006 paper)
    u8 sc_setting;

    // states
    struct tage_table_md*table_mds;
    struct tage_entry   *entries;

    i8  use_alt_on_na;  // 4-bit signed counter: >= 0 means use altpred on newly allocated entries
    u64 u_tick;         // conditional branches seen, for the u reset
    u64 rng;            // xorshift state for allocation choice

    u64 nflushes;

    u64 ghr;
    u64 phr;
    u64 GH;
    struct sc sc;

    // scratch
    u64     *_idx;
    tag_t   *_tag;
    struct tage_entry **_ti_entries;
};

static struct sc sc_init(struct arena *a, u8 sc_setting, u64 nentries_per_table)
{
    struct sc sc = {0};

    if (sc_setting >= SC_LOW) {
        sc.update_threshold= 23;
        sc.bias_pc      = arena_push_array(a, sc.bias_pc,       nentries_per_table);
        sc.bias_pclmap  = arena_push_array(a, sc.bias_pclmap,   nentries_per_table);

        if (sc_setting >= SC_MEDIUM) {
            sc.ii_bias = arena_push_array(a, sc.ii_bias, nentries_per_table);

            if (sc_setting >= SC_HIGH) {
                sc.f_bias = arena_push_array(a, sc.f_bias, nentries_per_table);
                sc.b_bias = arena_push_array(a, sc.b_bias, nentries_per_table);
                sc.i_bias = arena_push_array(a, sc.i_bias, nentries_per_table);
            }
        }
    }

    return sc;
}

#define XORSHIFT64_INITIAL 0x9E3779B97F4A7C15ull
static inline u64 xorshift64(u64 *s)
{
    u64 x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return *s = x;
}

// silly internal struct only for config (we are doing this because C doesn't have
// named parameters)
struct _tage_config {
    u64 rng_seed;

    u8 sc_setting;
    u64 idx_nbits;
    u64 path_nbits;
    struct array tc_Ls_array;
};

struct tage tage_init(struct arena *a, const struct _tage_config *cfg)
{
    struct tage tage = {0};

    const u64 idx_nbits         = cfg->idx_nbits;
    const u64 path_nbits        = cfg->path_nbits;
    const u64 *tc_Ls            = cfg->tc_Ls_array.start;
    const u64 ntagged_components= cfg->tc_Ls_array.len;
    const u64 ncomponents   = ntagged_components+1;
    __Assert(ntagged_components > 0);
    __Assert(mask_fits_u64(ncomponents)); // establish assumption
    __Assert(idx_nbits <= PCW_NBITS);
    __Assert(ntagged_components < idx_nbits); // path_fold rotates by table number < W
    __Assert(path_nbits <= 64);
    __Assert(idx_nbits_ge6(idx_nbits));

    tage.ntagged_components = ntagged_components;
    tage.idx_nbits          = idx_nbits;
    tage.path_nbits         = path_nbits;
    tage.u_reset_period     = 1 << 18;
    tage.sc_setting         = cfg->sc_setting;

    const u64 nentries_per_c = 1 << idx_nbits;
    const u64 ntotal_entries = nentries_per_c * ncomponents;
    tage.entries = arena_push_array(a, tage.entries, ntotal_entries);
    {
        struct tage_entry *e = tage.entries;
        for (u64 nbase_entries = nentries_per_c; nbase_entries--; ++e)
            e->sc = SC_WT;
        for (u64 ntc_entries = nentries_per_c*ntagged_components; ntc_entries--; ++e)
            e->ctr= SC3_WT;
    }

    tage.table_mds= arena_push_array(a, tage.table_mds, ncomponents);
    for (u64 ci = 1; ci < ncomponents; ++ci) {
        tage.table_mds[ci] = (struct tage_table_md) {
            .L          = tc_Ls[ci-1],
            .tag_nbits  = idx_nbits, // @Todo: this can be configurable per table/component
            .fi         = 0,
            .ft0        = 0,
            .ft1        = 0
        };
        __Assert(tage.table_mds[ci].tag_nbits >= 2 && tage.table_mds[ci].tag_nbits <= TAG_STORAGE_NBITS); // ft1 width >= 1
    }
    __Assert(tage.table_mds[ncomponents-1].L <= 64); // GH_LEN

    tage.use_alt_on_na  = 0; // weakly prefer
    tage.u_tick         = 0;
    tage.rng            = cfg->rng_seed;
    tage.nflushes       = 0;

    // @Consider: Seznec sets different 3 table sizes for base (bimodal), tagged components, and SC tables.
    // Consider if different table sizes are worth parameterizing.
    // @Consider: random initialization of bias (match Seznec)
    tage.ghr    = 0;
    tage.phr    = 0;
    tage.GH     = 0;
    tage.sc     = sc_init(a, tage.sc_setting, nentries_per_c);

    tage._idx = arena_push_array(a, tage._idx, ncomponents);
    tage._tag = arena_push_array(a, tage._tag, ncomponents);
    tage._ti_entries = arena_push_array(a, tage._ti_entries, ncomponents);
    return tage;
}

// Predict, count the misprediction, then update (immediate update), following
// Seznec & Michaud 2006, sections 3.2.1-3.2.4. ghr/phr are the histories *before* this branch.
void tage_update(struct tage *t, const struct branch_info *b_info)
{
    const pc_t pcw          = b_info->pcw;
    const b8 take           = b_info->take;
    const u64 ncomponents   = t->ntagged_components+1;
    const u64 idx_nbits     = t->idx_nbits;
    struct sc *sc           = &t->sc;
    if (!b_info->cond)
        goto UPDATE_HISTORY;

    #define USE_HCPRED
    // - hcpred defined in Seznec 2024, TAGE an engineering cookbook. Replaces altpred during lookup due to:
    //  1. marginal accuracy improvement
    //  2. (more important) clock period relief; unlike alt_ci, hcpred_ci is independent of provider_ci
    // - disable USE_HCPRED for the original TAGE experience (SC is not supported in this config because I don't care)

    const u64 nentries_per_c    = 1ull << idx_nbits;

    tage_compute_idxs_and_tags(
        // in
        pcw, t->phr, t->path_nbits, t->idx_nbits, ncomponents, t->table_mds,
        // out
        t->_idx, t->_tag
    );
    for (u64 ci = 0; ci < ncomponents; ++ci)
        t->_ti_entries[ci]= &t->entries[ci*nentries_per_c + t->_idx[ci]];

    tag_t *tag = t->_tag;
    struct tage_entry **ti_entries = t->_ti_entries;

    // 1. lookup phase
    u64 provider_ci = 0;
    u64 alt_ci      = 0;
#ifdef USE_HCPRED
    u64 hcpred_ci   = 0;
#endif
    for (u64 ci = ncomponents-1; ci >= 1; --ci) {
        const struct tage_entry *e = ti_entries[ci];
        if (e->vld && tag[ci] == e->tag) {
            // hit
            if (provider_ci && !alt_ci)
                alt_ci = ci;
            if (!provider_ci)
                provider_ci = ci;
#ifdef USE_HCPRED
            if (!hcpred_ci && !sc3_weak(e->ctr))
                hcpred_ci = ci;
#endif
        }
    }

    struct tage_entry *alt_e        = ti_entries[alt_ci];
    struct tage_entry *provider_e   = ti_entries[provider_ci];

    const u8 base_sc    = ti_entries[0]->sc;
    const b8 base_pred  = scn_take(base_sc, 2);

    const b8 provider_pred  = provider_ci ? scn_take(provider_e->ctr, 3) : base_pred;
    const b8 is_provider_na = provider_ci ? (provider_e->u == 0) && sc3_weak(provider_e->ctr) : 0; // na := newly allocated

    const b8 alt_pred   = alt_ci ? scn_take(alt_e->ctr, 3) : base_pred;
    const b8 alt_over_na= sscn_take(t->use_alt_on_na);
#ifdef USE_HCPRED
    const b8 hcpred_pred= hcpred_ci ? scn_take(ti_entries[hcpred_ci]->ctr, 3) : base_pred;
    b8 pred = (is_provider_na && alt_over_na) ? hcpred_pred : provider_pred;
    // b8 pred = alt_over_na ? hcpred_pred : provider_pred; // is_provider_na is dropped for reasons (just following Seznec 2024 Cookbook predictor.h)

    // const u64 BHIST     = sc->BrIMLI == 0   ? sc->BBHIST: ((sc->BBHIST & 15) + (sc->BrIMLI << 6)) ^ (sc->BrIMLI >> 4);
    const u64 BHIST     = sc->BrIMLI == 0   ? sc->BBHIST: ((sc->BBHIST & mask_from_nbits(4)) + (sc->BrIMLI << (idx_nbits - 4))) ^ (sc->BrIMLI >> 4);
        // @Note: in the original BHIST formula (see commented), BrIMLI << 6 works iff LOGBIAS=10 (equiv. of idx_nbits for SC tables)
        // We fixed it so it works for any idx_nbits.
    const u64 F_BrIMLI  = sc->BrIMLI == 0   ? t->phr    : sc->BrIMLI;
    const u64 F_TaIMLI  = (sc->TaIMLI == 0 || sc->TaIMLI == sc->BrIMLI) ? t->GH : sc->TaIMLI;

    // @Note: common patterns
    // Given n <= idx_nbits <= width(pcw). Since pcw is later down masked to idx_nbits (& mask_from_nbits(idx_nbits)),
    // let the bit positions [idx_nbits-1:0] be the "window".
    const u64 bias_lmap_idx     = provider_pred | (hcpred_pred << 1);  // 0..3
    const u64 bias_pc_idx       = (pcw          ^ (pcw >> (idx_nbits - 5)))                 & mask_from_nbits(idx_nbits);
        // Pattern 1: pcw ^ (pcw >> (idx_nbits - n)) := pcw[idx_nbits-1:0] ^ pcw[idx_nbits-n +: idx_nbits]
        // i.e. fold the top n bits in the pcw window into pcw's bottom n bit positions; fold in corresponding bits above
        // window into remaining bits in the window
        // @Note: only in-window bits shown

    // const u64 bias_pclmap_bank      = (bias_pc_idx >> (idx_nbits - 2)) ^ bias_lmap_idx;
    // const u64 bias_pclmap_inbank_idx= bias_pc_idx & mask_from_nbits(idx_nbits - 2);
    const u64 bias_pclmap_idx       = bias_pc_idx ^ (bias_lmap_idx << (idx_nbits - 2));
        // Pattern 2: pclmap_idx := {pc_idx[idx_nbits-1 -: 2] ^ lmap_idx[1:0], pc_idx[idx_nbits-3:0]}
        // 2-bit lmap_idx is folded into the top 2 bits of the pc_idx window. out = {bank:2, inbank_idx:idx_nbits-2}
        // Logically, you can think of the 2^idx_nbits entries of pclmap being divided into 4 2^(idx_nbits-2) banks.
        // The top 2 bits select the bank, the remaining bits index inside the bank. (@Note: this is the same trick
        // Seznec uses when hashing slot ordinal into TAGE lookup; the 2-bit ordinal folds into the top 2 bits of the index
        // to select one of 4 different banks)

    const u64 bias_FHIST_idx    = (((pcw        ^ (pcw >> (idx_nbits - 3))  ^ sc->FHIST)))  & mask_from_nbits(idx_nbits);
    const u64 bias_BHIST_idx    = (((pcw        ^ (pcw >> (idx_nbits - 4))  ^ BHIST)))      & mask_from_nbits(idx_nbits);
    const u64 bias_BrIMLI_idx   = (((pcw        ^ (pcw >> (idx_nbits - 6))  ^ F_BrIMLI)))   & mask_from_nbits(idx_nbits); relies_on(idx_nbits_ge6(idx_nbits));
    const u64 bias_TaIMLI_idx   = ((((pcw >> 4) ^ (pcw << (idx_nbits - 4))  ^ F_TaIMLI)))   & mask_from_nbits(idx_nbits);
        // Pattern 3: (pcw >> n) ^ (pcw << (idx_nbits - n)) := {pcw[n-1:0] ^ pcw[idx_nbits +: n], pcw[idx_nbits-1:n]}
        // a) iff idx_nbits == width(pcw), this is an n-bit rotate (shift out top)
        // b) otherwise it's 1) folding the bottom n bits of pcw into the top n bit positions of the window and 2)
        // folding the n bits right above the window into the top n bits of the window

    i64 sc_sum          = 0;
    b8 sc_low_sum_pred  = 0;
    b8 sc_all_sum_pred  = 0;

    if (t->sc_setting >= SC_LOW) {
        #define incval(ctr) (2*(ctr)+1)
        if (t->sc_setting == SC_LOW) {
            sc_sum += incval(sc->bias_gen);
            sc_sum += incval(sc->bias_lm[provider_pred]);
            sc_sum += incval(sc->bias_ap[hcpred_pred]);

        }

        sc_sum += incval(sc->bias_lmap[bias_lmap_idx]);
        sc_sum += incval(sc->bias_pc[bias_pc_idx])*2;
        sc_sum += incval(sc->bias_pclmap[bias_pclmap_idx]);
        sc_low_sum_pred= sc_sum >= 0;

        if (t->sc_setting >= SC_MEDIUM) {
            i64 sum_full = 0;
            sum_full += incval(sc->ii_bias[bias_BrIMLI_idx]);

            if (t->sc_setting == SC_HIGH) {
                sum_full += incval(sc->f_bias[bias_FHIST_idx]);
                sum_full += incval(sc->b_bias[bias_BHIST_idx]);
                sum_full += incval(sc->i_bias[bias_TaIMLI_idx]);

            }

            sc_sum += 2*sum_full;

        }
        sc_all_sum_pred = sc_sum >= 0;

        // TAGECONF = (abs(2 * gtable[HitBank][GGI[HitAssoc][HitBank] + HitAssoc].ctr + 1)) >> 1;
        // pred_taken = (TAGECONF != 3) || (abs(SUMSC) >= updatethreshold / 2) ? SCPRED : LongestMatchPred;

        const u8 tage_conf = provider_ci
            ?    (llabs(2 * ((i64)provider_e->ctr - 4) + 1)) >> 1
            : 3*((llabs(2 * ((i64)provider_e->sc  - 2) + 1)) >> 1);
        pred = (tage_conf != 3) || (llabs(sc_sum) >= sc->update_threshold/2) ? sc_all_sum_pred : provider_pred;

    }
#else
    b8 pred = (is_provider_na && alt_over_na) ? alt_pred : provider_pred;
#endif

    // check prediction
    t->nflushes += pred != take;

    // 2. update phase
    // update provider
    if (provider_ci)
        provider_e->ctr = scn_next(provider_e->ctr, 3, take);
    else
        provider_e->sc  = scn_next(provider_e->sc, 2, take);

#ifdef USE_HCPRED
    if (t->sc_setting >= SC_LOW) {
        if ((sc_all_sum_pred != take) || (llabs(sc_sum) < sc->update_threshold)) {
            #define scn_update(sc, n, take)     do {(sc) = scn_next((sc), (n), (take));} while (0)
            #define sscn_update(ssc, n, take)   do {(ssc) = sscn_next((ssc), (n), (take));} while (0)
            #define WIDTHRES 8
            scn_update(sc->update_threshold, WIDTHRES, sc_all_sum_pred != take);

            #define PERCWIDTH 6
            if (t->sc_setting == SC_LOW) {
                sscn_update(sc->bias_gen,               PERCWIDTH, take);
                sscn_update(sc->bias_lm[provider_pred], PERCWIDTH, take);
                sscn_update(sc->bias_ap[hcpred_pred],   PERCWIDTH, take);
            }
            
            sscn_update(sc->bias_lmap[bias_lmap_idx],       PERCWIDTH, take);
            sscn_update(sc->bias_pc[bias_pc_idx],           PERCWIDTH, take);
            sscn_update(sc->bias_pclmap[bias_pclmap_idx],   PERCWIDTH, take);

            if (t->sc_setting >= SC_MEDIUM) {
                sscn_update(sc->ii_bias[bias_BrIMLI_idx],   PERCWIDTH, take);
                if (t->sc_setting == SC_HIGH) {
                    sscn_update(sc->f_bias[bias_FHIST_idx], PERCWIDTH, take);
                    sscn_update(sc->b_bias[bias_BHIST_idx], PERCWIDTH, take);
                    sscn_update(sc->i_bias[bias_TaIMLI_idx],PERCWIDTH, take);
                }
            }
        }
    }

    if (provider_pred != alt_pred) {
        if (t->sc_setting == SC_NONE) {
            provider_e->u = scn_next(provider_e->u, 2, provider_pred == take);
        } else {
            if (provider_pred == take || sc_all_sum_pred == take) {
                provider_e->u = scn_next(provider_e->u, 2, provider_pred == take);
            }
        }
    }

    if ((hcpred_pred != provider_pred) && is_provider_na)
    // if ((hcpred_pred != provider_pred)) // is_provider_na is dropped for reasons (just following Seznec 2024 Cookbook predictor.h)
        t->use_alt_on_na = sscn_next(t->use_alt_on_na, 4, hcpred_pred == take);

    const b8 alloc = t->sc_setting == SC_NONE
        ? (provider_pred!= take) && (pred           != take) && (provider_ci < (ncomponents-1))
        : (provider_pred!= take) && (sc_low_sum_pred!= take) && (provider_ci < (ncomponents-1));
#else
    if (pred != alt_pred)
        provider_e->u = scn_next(provider_e->u, 2, pred == take);

    if ((alt_pred != provider_pred) && is_provider_na)
        t->use_alt_on_na = sscn_next(t->use_alt_on_na, 4, alt_pred == take);

    const b8 alloc = (pred != take) && (provider_pred != take) && (provider_ci < (ncomponents-1));
#endif

    if (alloc) {
        const u64 start_ci = provider_ci + 1;

        u64 alloc_ci;
        {
            u64 useless_mask= 0; relies_on(mask_fits_u64(ncomponents)); // rely on assumption
            for (u64 ci = start_ci; ci < ncomponents; ++ci)
                useless_mask |= ((u64) (ti_entries[ci]->u == 0)) << ci;
            u64 kept_useless_mask = t->rng & useless_mask;
            xorshift64(&t->rng);

            // (B) Avoiding ping-phenomenon:
            // every set bit needs all lower bits unset for ctzll reach it, making ctzll a probability halving search
            alloc_ci =  kept_useless_mask   ? __builtin_ctzll(kept_useless_mask):
                        useless_mask        ? __builtin_ctzll(useless_mask)     :
                        0;
        }

        if (alloc_ci) {
            *ti_entries[alloc_ci] = (struct tage_entry) {
                .tag= tag[alloc_ci],
                .ctr= take ? SC3_WT : SC3_WN,
                .u  = 0, // strong not useful
                .vld= 1
            };

        } else {
            // base predictor is never allocated, so ci == 0 means not found
            for (u64 ci = start_ci; ci < ncomponents; ++ci)
                --ti_entries[ci]->u;
        }
    }

    // periodic u reset (@Note: no effect on accuracy on course workloads; consider dropping)
    if (++t->u_tick % t->u_reset_period == 0) {
        // alternatingly every period, clear MSB or clear LSB
        u8 keep = ((t->u_tick / t->u_reset_period) & 1) ? 0b01 : 0b10;
        for (u64 e = 0; e < ncomponents*nentries_per_c; ++e)
            t->entries[e].u &= keep;
    }

UPDATE_HISTORY:;
    // folded histories: shift in `take`, shift out the bit at age L-1
    for (u64 ci = 1; ci < ncomponents; ++ci) {
        struct tage_table_md *ti = &t->table_mds[ci];
        u64 L   = ti->L;
        u64 T   = ti->tag_nbits;
        b8  out = (t->ghr >> (L-1)) & 1;
        ti->fi  = update_fh(ti->fi,  idx_nbits, (L-1) % idx_nbits,  take, out);
        ti->ft0 = update_fh(ti->ft0, T,         (L-1) % T,          take, out);
        ti->ft1 = update_fh(ti->ft1, T-1,       (L-1) % (T-1),      take, out);
    }

    const u64 targetw  = b_info->targetw;
#ifdef USE_HCPRED
    #define SC_REGION_NBITS 4 // 64B region = 16 words
    // #define SC_REGION_NBITS 1
    const i64 imli_max = mask_from_nbits(idx_nbits);

    if (take && targetw > pcw)
        sc->FHIST = (sc->FHIST << 3) ^ targetw ^ (pcw << 1);

    if (!b_info->jalr) {
        if (take && targetw < pcw) {
            const u64 target_region = targetw  >> SC_REGION_NBITS;
            const u64 pc_region     = pcw      >> SC_REGION_NBITS;

            if (target_region == sc->LastBack) {
                sc->TaIMLI += sc->TaIMLI < imli_max;
            } else {
                sc->BBHIST = (sc->BBHIST << 1) ^ sc->LastBack;
                sc->TaIMLI = 0;
            }

            if (pc_region == sc->LastBackPC) {
                sc->BrIMLI += sc->BrIMLI < imli_max;
            } else {
                sc->BBHIST = (sc->BBHIST << 1) ^ sc->LastBackPC;
                sc->BrIMLI = 0;
            }

            sc->LastBack    = target_region;
            sc->LastBackPC  = pc_region;
        }

    }
#endif
    update_ghr(&t->ghr, take);
    update_phr(&t->phr, pcw, targetw, take);
    update_GH(&t->GH, pcw, targetw, take);

    #undef USE_HCPRED
}

struct basic_block {
    pc_t entry_pcw;
    pc_t next_pcw;  // exclusive end
    u64 nbranches;
    const struct branch_info *b_infos; // slice into backing hist.b_nfos

    // history leading up to (but excluding) basic block
    u64 ghr;
    u64 phr;
    u64 GH;
};

struct sub_block_shape {
    u64 align_nbits;
    u64 nbranch_slots;

    // @Note: these parameters break up basic blocks into canonical sub-blocks according to two rules:
    // 1. end alignment: a block that spans an alignment boundary must split into two sub-blocks joined at that boundary
    // 2. slot capacity: a sub-block may not contain more branches then the nbranch_slots capacity. If already at capacity,
    // the next added branch will start a new sub-block at that branch's pcw.
    // e.g. if nbranch_slots = 3, it can store up to A. (3 cond) OR B. (2 cond followed by 1 uncond). This arrangement is possible
    // because the tail slot is dual-purpose (stores 3rd cond in A., uncond in B.)
    //
    // Q: Does direction prediction need to be constrained by *all* sub-block rules?
    // A: No. Only the BTB does.
    // 1. Keep alignment only (current): woff index the full alignment. We can even choose a different sub-block for TAGE,
    // but this is probably not advisable if BTB and TAGE go out of sync (but I didn't think so hard about this one...
    // it's possible this isn't a problem if both alignments are pow2 aligned <which they will be>)
    // 2. Keep branch slot capacity only (Seznec's branch ordinals): e.g. for nbranch_slots = 4, use a 2-bit ordinal to
    // identify the branch's slot position in the sub-block. Cost: complexity (I'm lazy). Also it seems possible that an ordinal can
    // misidentify the branch if the BTB/TAGE go out of sync (e.g. BTB adds a new branch before existing ones in a sub-block
    // that TAGE doesn't know about).
    // 3. Keep neither (store the full pcw of the exit): now the exit can be arbitrarily far (down) from the entry.
    // i.e. we are storing full unconstrained bbs. Cost: 14 bits to store full pcw. Expensive!
    // Whenever a TAGE sub-block spans several BTB sub-blocks, TAGE can idle while BTB walks/munches through them.
    // The BTB can idle similarly by storing a "skip N upcoming sub-blocks" counter. A BTB that is pc-only indexed
    // must store the line's contents, but a BTB that is hash(pc, history) indexed <with confidence gating>
    // can cull never taken cond branches to conserve slots (at the cost of storing multiple "history-conditioned"
    // views of the same line).
};

// @Definitions:
// - bb := basic block (it's actually a fetch block with embedded strongly biased not-taken branches)
// - bb alignment size := 2^align_nbits words; a bb can begin at any (word-aligned) address but it must terminate before
// or at the next alignment boundary; also the maximum size of the bb
struct bb_tage_entry {
    // shared
    tag_t tag;
    pc_t woff;  // word offset of exit branch (pcw[align_nbits-1:0])
                // @Note/@Test: Seznec uses branch ordinals instead but I like this because it's stable to branches re-ordering
    u16 vld : 1;

    // tagged component
    u16 ctr : 3;
    u16 u   : 2;

    // base component
    u16 sc  : 2; // @Note: technically we can treat ctr as a 2-bit sc but that would be confusing
};

// 64 basic
// tage keyed by bb entry address
struct bb_tage {
    // parameters
    u64 ntagged_components;
    u64 idx_nbits;
    u64 path_nbits;     // path history bits folded into the index (16 in the 2006 paper)
    u64 u_reset_period; // conditional branches between u-column resets (256K in the 2006 paper)

    // states
    struct tage_table_md *table_mds;// @Note: index 0 is base (ignored)
    struct bb_tage_entry *entries;  // @Note: base entries ignore their tags (base is the only untagged component) and ctr (use 2-bit sc instead)

    i8  use_alt_on_na;  // 4-bit signed counter: >= 0 means use altpred on newly allocated entries
    u64 u_tick;         // conditional branches seen, for the u reset
    u64 rng;            // xorshift state for allocation choice

    u64 nflushes;
    // u64 ndecode_resteers;

    // scratch
    u64     *_idx;
    tag_t   *_tag;
    struct bb_tage_entry **_ti_entries;
};

struct bb_tage bb_tage_init(struct arena *a, const struct _tage_config *cfg)
{
    struct bb_tage tage = {0};

    const u64 idx_nbits         = cfg->idx_nbits;
    const u64 path_nbits        = cfg->path_nbits;
    const u64 *tc_Ls            = cfg->tc_Ls_array.start;
    const u64 ntagged_components= cfg->tc_Ls_array.len;
    const u64 ncomponents   = ntagged_components+1;
    __Assert(ntagged_components > 0);
    __Assert(mask_fits_u64(ncomponents)); // establish assumption
    __Assert(idx_nbits <= PCW_NBITS);
    __Assert(ntagged_components < idx_nbits); // path_fold rotates by table number < W
    __Assert(path_nbits <= 64);

    tage.ntagged_components = ntagged_components;
    tage.idx_nbits          = idx_nbits;
    tage.path_nbits         = path_nbits;
    tage.u_reset_period     = 1 << 18;

    const u64 nentries_per_c    = 1ull << idx_nbits;
    const u64 ntotal_entries    = nentries_per_c * ncomponents;
    tage.entries = arena_push_array(a, tage.entries, ntotal_entries);
    {
        struct bb_tage_entry *e = tage.entries;
        for (u64 nbase_slots = nentries_per_c; nbase_slots--; ++e)
            e->sc = SC_WT;
            // e->sc = SC_WN;
        for (u64 ntc_slots = nentries_per_c*ntagged_components; ntc_slots--; ++e)
            e->ctr= SC3_WT;
    }

    tage.table_mds= arena_push_array(a, tage.table_mds, ncomponents);
    for (u64 ci = 1; ci < ncomponents; ++ci) {
        tage.table_mds[ci] = (struct tage_table_md) {
            .L          = tc_Ls[ci-1],
            .tag_nbits  = idx_nbits, // @Todo: this can be configurable per table/component
            .fi         = 0,
            .ft0        = 0,
            .ft1        = 0
        };
        __Assert(tage.table_mds[ci].tag_nbits >= 2 && tage.table_mds[ci].tag_nbits <= TAG_STORAGE_NBITS); // ft1 width >= 1
    }
    __Assert(tage.table_mds[ncomponents-1].L <= 64); // GH_LEN

    tage.use_alt_on_na  = 0; // weakly prefer
    tage.u_tick         = 0;
    tage.rng            = cfg->rng_seed;
    tage.nflushes       = 0;

    tage._idx = arena_push_array(a, tage._idx, ncomponents);
    tage._tag = arena_push_array(a, tage._tag, ncomponents);
    tage._ti_entries = arena_push_array(a, tage._ti_entries, ncomponents);
    return tage;
}

/* @Design: basic-block TAGE table and lookup organization
Each table (base component, tagged component, or sc voter) is logically an array of rows. In tagged tables, each row must
store its own valid bit and tag.

Let a sub-block store up to 4 branch slots.
1. Our design: each row (: struct bb_tage_entry) corresponds to a sub-block, but stores the information of only ONE
branch slot in the sub-block: the "woff" and prediction counter (sc for base, ctr for tagged) of the *most frequently taken exit branch*.
    row = {[vld, tag *], sc/ctr, woff} <- table[hash(entry_pcw, [history *])]     * : only for tagged components

@Note:
- Our design can be modified to store the two (or more) of the most frequently taken exits per sub-block. Then
we can retain the prediction counter/usefulness strength of the 2nd most frequent exit (which Seznec's appears to have).
- we can also store the exit's slot ordinal instead of woff (fewer bits for misidentification tradeoff)

2. Seznec's design: each row corresponds to one branch slot in the sub-block; it stores the slot's prediction counter.
    for i in slot_ordinals:=[0, 1, 2, 3]:
        row_i = {[vld, tag *], sc/ctr} <- table[hash(entry_pcw, i, [history*])]

The hash is structured such the top 2 bits of the computed row indices rotate [0, 1, 2, 3], and so each row can be read
from 4 different banks in parallel. Fallthrough if all slots predict not-take; else exit at lowest ordinal slot that predicts taken.
(@Note: you can also use woff instead of slot ordinals. You just need an identifier that distinguishes branches in the same sub-block
by ascending position order; just renumber this identifier to [0...nslots-1] to recover the same ordinals).

3. Combo: each row corresponds to a sub-block and stores the prediction counters of ALL branch slots in the sub-block
(ordered by slot ordinal).
    row = {[tag *], [{vld0, sc/ctr0}, ... {vld3, sc/ct3}]} <- table[hash(entry_pcw, [history*])]

@Design: approaching per-branch tage performance on (ahead_)bb_tage:
Our design 1. suffers a mispred performance gap with per-branch TAGE due to different default base table prediction behavior.
For whatever reason, on our course workloads, it is empirically advantageous to default-predict taken on branches you
encounter for the first time. A first-indexed base entry gives taken in tage but mostly fallthrough in bb_tage
(SC_WT with woff = 0, where there is usually no branch).

We can close the default behavior gap either by (@Todo):
a) switching the base table to design 2. or 3., which gives each slot in the sub-block an opportunity to default-predict "SC_WT"
(@Note: changing tagged tables to 2. or 3. did not meaningfully affect performance.)
b) staying with design 1., but introduce a valid bit per base. (The problem in 1. is base doesn't know if a branch
is encountered for the first time; adding a valid bit fixes this.) If base entry is invalid, predict the first conditional
branch as taken. ahead_bb_tage still lags because training is split across the full_code rows

Both fixes are deferred because they only promise cold miss reductions.

@CORRECTION: The first-encounter explanation is NOT enough to explain the full gap (and Seznec's design seems to work
better **even for tagged tables**). Try test_bb_vs_perbranch.c on -O1/2. When you get multiple hard-to-predict branches
in the same sub-block, design 1 will suffer from more steady state mispredictions too since it only learns one exit.
The explanation seemed sufficient for course workloads because they almost never contain more than 1 hard-to-predict
conditional branch per sub-block.
*/
void bb_tage_update(struct bb_tage *t, const struct basic_block *bb, const struct sub_block_shape *btb_sb_shape)
{
    // @Todo: worthwhile optimizations (slop)
    // - add loop predictor
    // - two allocations per flush: when a flush allocates an entry, also allocate a second one at least two tables higher. A branch that needs long
    // history then gets there in fewer flushes.

    if (bb->nbranches == 0)
        return;
    const struct branch_info *last_branch = &bb->b_infos[bb->nbranches-1];
    const u64 ncond_branches = bb->nbranches - !last_branch->cond;

    const u64 ncomponents       = t->ntagged_components+1;
    const u64 idx_nbits         = t->idx_nbits;
    if (ncond_branches == 0)
        goto UPDATE_HISTORY;
    const struct branch_info *last_cond_branch = &bb->b_infos[ncond_branches-1];
    const pc_t last_cond_branch_woff = last_cond_branch->pcw & mask_from_nbits(btb_sb_shape->align_nbits);

    const pc_t entry_pcw = bb->entry_pcw;
    const u64 phr = bb->phr;

    #define USE_HCPRED
    // hcpred defined in Seznec 2024, TAGE an engineering cookbook. Replaces altpred during lookup due to:
    // 1. marginal accuracy improvement
    // 2. (more important) clock period relief; unlike alt_ci, hcpred_ci is independent of provider_ci
    const u64 nentries_per_c    = 1ull << idx_nbits;

    tage_compute_idxs_and_tags(
        // in
        entry_pcw, phr, t->path_nbits, t->idx_nbits, ncomponents, t->table_mds,
        // out
        t->_idx, t->_tag
    );
    for (u64 ci = 0; ci < ncomponents; ++ci)
        t->_ti_entries[ci]= &t->entries[ci*nentries_per_c + t->_idx[ci]];

    tag_t *tag = t->_tag;
    struct bb_tage_entry **ti_entries = t->_ti_entries;

    // 1. lookup phase
    u64 provider_ci = 0;
    u64 alt_ci      = 0;
#ifdef USE_HCPRED
    u64 hcpred_ci   = 0;
#endif
    for (u64 ci = ncomponents-1; ci >= 1; --ci) {
        const struct bb_tage_entry *e = ti_entries[ci];
        if (e->vld && tag[ci] == e->tag) {
            // hit
            if (provider_ci && !alt_ci)
                alt_ci = ci;
            if (!provider_ci)
                provider_ci = ci;
#ifdef USE_HCPRED
            if (!hcpred_ci && !sc3_weak(e->ctr))
                hcpred_ci = ci;
#endif
        }
    }

    struct bb_tage_entry *alt_e        = ti_entries[alt_ci];
    struct bb_tage_entry *provider_e   = ti_entries[provider_ci];

    const u8 base_sc    = ti_entries[0]->sc;
    const b8 base_pred  = scn_take(base_sc, 2);

    const pc_t provider_woff= provider_e->woff;
    const b8 provider_pred  = provider_ci ? scn_take(provider_e->ctr, 3) : base_pred;
    const b8 is_provider_na = provider_ci ? (provider_e->u == 0) && sc3_weak(provider_e->ctr) : 0; // na := newly allocated

    const pc_t alt_woff = alt_e->woff;
    const b8 alt_pred   = alt_ci ? scn_take(alt_e->ctr, 3) : base_pred;
    const b8 alt_over_na= sscn_take(t->use_alt_on_na);
#ifdef USE_HCPRED
    const pc_t hcpred_woff  = ti_entries[hcpred_ci]->woff;
    const b8 hcpred_pred    = hcpred_ci ? scn_take(ti_entries[hcpred_ci]->ctr, 3) : base_pred;
    const pc_t pred_woff= (is_provider_na && alt_over_na) ? hcpred_woff : provider_woff;
    const b8 pred       = (is_provider_na && alt_over_na) ? hcpred_pred : provider_pred;
#else
    const pc_t pred_woff= (is_provider_na && alt_over_na) ? alt_woff : provider_woff;
    const b8 pred       = (is_provider_na && alt_over_na) ? alt_pred : provider_pred;
#endif

    // check prediction
    const b8 take = last_cond_branch->take;

    // end_pcw :=
    // if (predict exit at or before last insn in line), pcw of predicted exit
    // else (fallthrough), sentinel (pcw of first insn of contiguously next line)
    // @Note: if predicted exit is not actually a branch in BTB (could happen due to multiple
    // lines aliasing to same TAGE entry), it will be treated as fallthrough
    const pc_t line_pcw     = entry_pcw & ~mask_from_nbits(btb_sb_shape->align_nbits);
    const pc_t next_line_pcw= line_pcw + (1 << btb_sb_shape->align_nbits);
    const pc_t real_end_pcw = take ? last_cond_branch->pcw : next_line_pcw;
    pc_t pred_end_pcw       = next_line_pcw;
    pc_t provider_end_pcw   = next_line_pcw;
    pc_t alt_end_pcw        = next_line_pcw;
#ifdef USE_HCPRED
    pc_t hcpred_end_pcw     = next_line_pcw;
#endif
    for (u64 i = 0; i < ncond_branches; ++i) {
        // searching the (perfect) "BTB" for the supposed predicted exit
        const pc_t pcw = bb->b_infos[i].pcw;
        if (pred            && (pcw == (line_pcw + pred_woff))      ) pred_end_pcw      = pcw;
        if (provider_pred   && (pcw == (line_pcw + provider_woff))  ) provider_end_pcw  = pcw;
        if (alt_pred        && (pcw == (line_pcw + alt_woff))       ) alt_end_pcw       = pcw;
#ifdef USE_HCPRED
        if (hcpred_pred     && (pcw == (line_pcw + hcpred_woff))    ) hcpred_end_pcw    = pcw;
#endif
    }

    const b8 pred_right     = pred_end_pcw      == real_end_pcw;
    const b8 provider_right = provider_end_pcw  == real_end_pcw;
    const b8 alt_right      = alt_end_pcw       == real_end_pcw;
#ifdef USE_HCPRED
    const b8 hcpred_right   = hcpred_end_pcw    == real_end_pcw;
#endif
    t->nflushes += !pred_right;

    if (pred_end_pcw < real_end_pcw) {
        // exit_unknown_continue flush:
        // @Note: TAGE predicted "exit at X", but X resolved not-taken and this bb has at least one more conditional branch.
        // The CPU resumes fetch at X+1 but does not yet know–– even with a perfect BTB, which only gives positions––
        // whether a later branch Y is the exit, or whether the bb any exit at all.
        //
        // Hardware updates TAGE for this bb only as soon as its exit conditions are known:
        // 1. Y, the first taken branch after X, resolves (exit at Y), or
        // 2. no exit: every remaining conditional branch in the bb resolves not-taken.
        // @Note: In practice, an update will be held in the BPU update queue until the exit conditions are known.
        //
        // Meanwhile, a recovery policy must guess the current line's exit conditions to direct the resumed fetch.
        // - this guess can be generated without consulting TAGE again for this line).
        // - the prediction generated by the recovery policy does not train the BPU; no counter, u, allocation, use_alt_on_na or history update.
        //
        // Q1: Why not immediately push an incomplete-info update indexed at hash(entry pcw X+1, history) to BTB/TAGE?
        // A1: @Definition: A canonical sub-block is a sub-block whose entry address is used under perfect prediction (or
        // a member of the set of sub-blocks obtained by breaking up the executed branch trace left->to->right greedily according
        // to the sub-block's two rules).
        //
        // Since, when TAGE learns to predict this bb accurately control flow will never enter at X+1, the X+1-keyed entry
        // will be non-canonical (i.e. useless i.e. pollution). The sub-block must still be trained once, when its real exit
        // is known (using the original lookup).
        //
        // Q2: Why no need to lookup this bb in TAGE again during recovery?
        // A: entry_pcw / ghr / phr have not changed (they only update after a full canonical sub-block), so another lookup
        // would just yield the same provider and spurious early exit.

        // recovery policy 1: predict fallthrough (naive)
        // t->nflushes += take; // Y's flush, if Y exists. X's flush is already counted by !pred_right

        // recovery policy 2:
        // Let S := {c \in {provider, hcpred, and alt} | c did not predict taken at or before X (since X's flush just proved them wrong)}
        // 1. If S is nonempty with longest-history member m:
        // a) if m predicts an exit after X, predict exit there
        // b) else (m predicts not-taken), predict fallthrough if m's ctr/sc is not weak
        // 2. otherwise, predict exit at the first branch after X in the block whose target is backward (exploit loops)
        // 3. if none exists, predict fallthrough
        // 4. if the exit condition is still not known repeat at 1.

        const b8 base_weak      = (base_sc == SC_WN) || (base_sc == SC_WT);
        const b8 provider_weak  = provider_ci   ? sc3_weak(provider_e->ctr) : base_weak;
        const b8 alt_weak       = alt_ci        ? sc3_weak(alt_e->ctr)      : base_weak;

        pc_t guess_end_pcw = pred_end_pcw;
        do {
            const pc_t x_pcw = guess_end_pcw;
            b8 guess_backward = 1; // S is empty, or m is a weak not-taken
            guess_end_pcw = next_line_pcw;// 3.

            // 1. shortest history first, so the longest member of S has the last word
    #ifdef USE_HCPRED
            if (hcpred_end_pcw > x_pcw) {
                guess_end_pcw   = hcpred_end_pcw;
                guess_backward  = !hcpred_pred && !hcpred_ci && base_weak; // only the base can be weak
            }
    #endif
            if (alt_end_pcw > x_pcw) {
                guess_end_pcw   = alt_end_pcw;
                guess_backward  = !alt_pred && alt_weak;
            }
            if (provider_end_pcw > x_pcw) {
                guess_end_pcw   = provider_end_pcw;
                guess_backward  = !provider_pred && provider_weak;
            }

            // 2.
            if (guess_backward) {
                for (u64 i = 0; i < ncond_branches; ++i) {
                    const struct branch_info *b_info = &bb->b_infos[i];
                    if (b_info->pcw > x_pcw && b_info->targetw <= b_info->pcw) {
                        guess_end_pcw = b_info->pcw;
                        break;
                    }
                }
            }

            t->nflushes += guess_end_pcw != real_end_pcw;
        } while (guess_end_pcw < real_end_pcw); // 4.
    }

    // 2. update phase
    // update provider
    if (provider_right) {
        // reinforce (toward the edge)
        if (provider_ci)    provider_e->ctr = scn_next(provider_e->ctr, 3, provider_pred);
        else                provider_e->sc  = scn_next(provider_e->sc,  2, provider_pred);

    } else {
        const b8 is_exit_confidence_weak = provider_ci ? sc3_weak(provider_e->ctr) : (provider_e->sc == SC_WN) || (provider_e->sc == SC_WT);

        if (is_exit_confidence_weak) {
            // initialize at middle
            if (provider_ci)provider_e->ctr = take ? SC3_WT : SC3_WN;
            else            provider_e->sc  = take ? SC_WT  : SC_WN;
            provider_e->woff = last_cond_branch_woff;

        } else {
            // curtail (toward the middle)
            if (provider_ci)provider_e->ctr = scn_next(provider_e->ctr, 3, !provider_pred);
            else            provider_e->sc  = scn_next(provider_e->sc,  2, !provider_pred);
        }
    }

#ifdef USE_HCPRED
    if (provider_right != alt_right)
        provider_e->u = scn_next(provider_e->u, 2, provider_right);

    if ((hcpred_right != provider_right) && is_provider_na)
        t->use_alt_on_na = sscn_next(t->use_alt_on_na, 4, hcpred_right);
#else
    if (pred_right != alt_right)
        provider_e->u = scn_next(provider_e->u, 2, pred_right);

    if ((alt_right != provider_right) && is_provider_na)
        t->use_alt_on_na = sscn_next(t->use_alt_on_na, 4, alt_right);
#endif

    if (!pred_right  && !provider_right && provider_ci < (ncomponents-1)) {
        const u64 start_ci = provider_ci + 1;

        u64 alloc_ci;
        {
            u64 useless_mask= 0; relies_on(mask_fits_u64(ncomponents)); // rely on assumption
            for (u64 ci = start_ci; ci < ncomponents; ++ci)
                useless_mask |= ((u64) (ti_entries[ci]->u == 0)) << ci;
            u64 kept_useless_mask = t->rng & useless_mask;
            xorshift64(&t->rng);

            // (B) Avoiding ping-phenomenon:
            // every set bit needs all lower bits unset for ctzll reach it, making ctzll a probability halving search
            alloc_ci =  kept_useless_mask   ? __builtin_ctzll(kept_useless_mask):
                        useless_mask        ? __builtin_ctzll(useless_mask)     :
                        0;
        }

        if (alloc_ci) {
            *ti_entries[alloc_ci] = (struct bb_tage_entry) {
                .tag    = tag[alloc_ci],
                .woff   = last_cond_branch_woff,
                .ctr    = take ? SC3_WT : SC3_WN,
                .u      = 0, // strong not useful
                .vld    = 1
            };

        } else {
            // base predictor is never allocated, so ci == 0 means not found
            for (u64 ci = start_ci; ci < ncomponents; ++ci)
                --ti_entries[ci]->u;
        }
    }

    for (u64 i = 0; i < ncond_branches; ++i) {
        // periodic u reset (@Note: no effect on accuracy on course workloads; consider dropping)
        if (++t->u_tick % t->u_reset_period == 0) {
            // alternatingly every period, clear MSB or clear LSB
            u8 keep = ((t->u_tick / t->u_reset_period) & 1) ? 0b01 : 0b10;
            for (u64 e = 0; e < ncomponents*nentries_per_c; ++e)
                t->entries[e].u &= keep;
        }
    }

UPDATE_HISTORY:;
    // folded histories: shift in `take`, shift out the bit at age L-1
    u64 ghr = bb->ghr;
    for (u64 i = 0; i < bb->nbranches; ++i) {
        const b8 take_i = bb->b_infos[i].take;
        for (u64 ci = 1; ci < ncomponents; ++ci) {
            struct tage_table_md *ti = &t->table_mds[ci];
            u64 L   = ti->L;
            u64 T   = ti->tag_nbits;
            b8  out = (ghr >> (L-1)) & 1;
            ti->fi  = update_fh(ti->fi,  idx_nbits, (L-1) % idx_nbits,  take_i, out);
            ti->ft0 = update_fh(ti->ft0, T,         (L-1) % T,          take_i, out);
            ti->ft1 = update_fh(ti->ft1, T-1,       (L-1) % (T-1),      take_i, out);
        }

        update_ghr(&ghr, take_i);
    }

    #undef USE_HCPRED
}

struct ahead_sc_slot {
    // u64 update_threshold;
    // i64 sc_sum;
    // b8 sc_low_sum_pred;
    // b8 sc_all_sum_pred;

    // low only
    // i8 bias_gen;
    // i8 bias_lm[2];
    // i8 bias_ap[2];

    // all
    i8 bias_lmap[4];
    i8 bias_pc;
    i8 bias_pclmap[4];  // all 4 banks are read ahead, then late-selected by bias_lmap_idx (needs TAGE)

    // medium or higher
    i8 ii_bias;

    // full only
    i8 f_bias;
    i8 b_bias;
    i8 i_bias;

    // u64 bias_lmap_idx;
    u64 bias_pc_idx;
    // u64 bias_pclmap_idx;

    u64 bias_BrIMLI_idx;
    u64 bias_FHIST_idx;
    u64 bias_BHIST_idx;
    u64 bias_TaIMLI_idx;
};

struct sc_slot_scratch {
    i64 sc_sum;
    // b8  sc_low_sum_pred;
    b8  sc_all_sum_pred;

    u8 hcpred_pred  : 1;
    u8 provider_pred: 1;
    u64 bias_lmap_idx;

    u64 bias_pclmap_idx;
};

struct ahead_queue_el {
    // struct bb_tage_entry lookup[MAX_NCOMPONENTS][1<<LOG2_MAX_NFULL_CODES];
    // struct bb_tage_entry *base_lookup;  // base_lookup[nbase_codes];
    // struct bb_tage_entry *tc_lookup;    // tc_lookup[ntagged_components][ntc_codes];
    struct bb_tage_entry base_lookup;   // base_lookup;
    struct bb_tage_entry *tc_lookup;    // tc_lookup[ntagged_components];
    struct ahead_sc_slot *sc;           // sc[nbranch_slots]

    u64     *idx;                       // idx[ncomponents];
    tag_t   *tag;                       // tag[ntagged_components];
                                        // @Warning: tc_lookup and tag are -1 biased to allow indexing by ci instead of (ci-1);
                                        // tc_lookup[0], tag[0] are invalid accesses
    u64     base_code;
    u64     tc_code;
    u64     sc_code;
};

struct ahead_queue {
    u64 head;
    u64 tail;
    u64 depth;      // must be pow2
    u64 log2_depth; // must be pow2
    struct ahead_queue_el *els;

    // u64 age;    // in canonical sub-block cycles (assuming we get a canonical sb per cycle)
};
struct _ahead_bb_tage_config {
    struct _tage_config tage_cfg;
    struct sub_block_shape sb_shape;
    const u64 base_ahead_ncycles;   // recommend 0 (combinational)
    const u64 tc_ahead_ncycles;     // recommend 2 <tc := tagged component>
    const u64 sc_ahead_ncycles;     // recommend 1
};

struct ahead_bb_tage {
    // parameters
    u64 ntagged_components;
    u64 idx_nbits;
    u64 path_nbits;     // path history bits folded into the index (16 in the 2006 paper)
    u64 u_reset_period; // conditional branches between u-column resets (256K in the 2006 paper)

    struct sub_block_shape sb_shape;
    u64 base_ahead_ncycles;
    u64 tc_ahead_ncycles;
    u64 sc_ahead_ncycles;
    u64 max_ahead_ncycles;
    u8 sc_setting;
    // u64 ahead_ncycles;
    // u64 select_ncycles; // not really used except in setup
    // u64 lookup_ncycles; // not really used except in setup

    // states
    struct tage_table_md *table_mds;    // @Note: index 0 is base (ignored)
    struct bb_tage_entry *base_entries; // base_entries[nbase_codes], @Note: base entries ignore their tags (base is the only untagged component) and ctr (use 2-bit sc instead)
    struct bb_tage_entry *tc_entries;   // tc_entries[ntagged_components][ntc_codes] @Warning: -1 biased

    i8  use_alt_on_na;  // 4-bit signed counter: >= 0 means use altpred on newly allocated entries
    u64 u_tick;         // conditional branches seen, for the u reset
    u64 rng;            // xorshift state for allocation choice

    u64 nflushes;
    // u64 ndecode_resteers;
    struct sc *sc;  // sc[nbranch_slots]; histories (IMLI, FHIST, BBHIST...) are global, so only sc[0]'s are maintained

    // scratch
    u64     *_idx;  // _idx[ncomponents]
    tag_t   *_tag;  // _tag[ncomponents]
    struct bb_tage_entry **_lookup_ti_entries;
    struct bb_tage_entry **_update_ti_entries;
    struct sc_slot_scratch *_sc_slot_scratch;

    // ahead queue
    struct ahead_queue q;
};

struct ahead_bb_tage ahead_bb_tage_init(struct arena *a, const struct _ahead_bb_tage_config *cfg)
{
    struct ahead_bb_tage tage = {0};

    const struct _tage_config *tage_cfg = &cfg->tage_cfg;

    const u64 idx_nbits         = tage_cfg->idx_nbits;
    const u64 path_nbits        = tage_cfg->path_nbits;
    const u64 *tc_Ls            = tage_cfg->tc_Ls_array.start;
    const u64 ntagged_components= tage_cfg->tc_Ls_array.len;
    const u64 ncomponents   = ntagged_components+1;
    __Assert(ntagged_components > 0);
    __Assert(mask_fits_u64(ncomponents)); // establish assumption
    __Assert(idx_nbits <= PCW_NBITS);
    __Assert(ntagged_components < idx_nbits); // path_fold rotates by table number < W
    __Assert(path_nbits <= 64);

    tage.ntagged_components = ntagged_components;
    tage.idx_nbits          = idx_nbits;
    tage.path_nbits         = path_nbits;
    tage.u_reset_period     = 1 << 18;

    // // lookup -> select -> pred
    // const u64 select_ncycles= 1;
    // const u64 lookup_ncycles= 2;
    // __Assert((select_ncycles + lookup_ncycles) >= 1);
    // const u64 ahead_ncycles = lookup_ncycles + select_ncycles - 1; // = 0 reduces to bb_tage
    //     // ahead_ncycles = 0 := predict the current block
    //     // ahead_ncycles = 1 := predict the next block (1 block outcome, current, unknown)
    //     // ahead_ncycles = n := predict n blocks into the future (n block outcomes unknown)
    const u64 max_ahead_ncycles = max(cfg->base_ahead_ncycles, max(cfg->tc_ahead_ncycles, cfg->sc_ahead_ncycles));
    tage.base_ahead_ncycles = cfg->base_ahead_ncycles;
    tage.tc_ahead_ncycles   = cfg->tc_ahead_ncycles;
    tage.sc_ahead_ncycles   = cfg->sc_ahead_ncycles;
    tage.max_ahead_ncycles  = max_ahead_ncycles;

    const struct sub_block_shape *sb_shape = &cfg->sb_shape;
    tage.sb_shape = cfg->sb_shape;
    const u64 nsb_codes = sb_shape->nbranch_slots + 1;
    u64 nbase_codes = 1;
    u64 ntc_codes   = 1;
    u64 nsc_codes   = 1;
    for (u64 i = 0; i < max_ahead_ncycles; ++i) {
        if (i < cfg->base_ahead_ncycles)nbase_codes *= nsb_codes;
        if (i < cfg->tc_ahead_ncycles)  ntc_codes   *= nsb_codes;
        if (i < cfg->sc_ahead_ncycles)  nsc_codes   *= nsb_codes;
    }

    {
        struct ahead_queue *q       = &tage.q;
        const u64 queue_depth       = rup_pow2(max_ahead_ncycles+1);
        const u64 log2_queue_depth  = __builtin_ctzll(queue_depth);
        q->depth = queue_depth;
        q->log2_depth = log2_queue_depth;
        q->head = 0;
        q->tail = 0;
        q->els = arena_push_array(a, q->els, queue_depth);

        struct bb_tage_entry *tc_lookup_base = arena_push_array(a, tc_lookup_base,   queue_depth*ntagged_components);
        u64     *idx_base = arena_push_array(a, idx_base, queue_depth*ncomponents);
        tag_t   *tag_base = arena_push_array(a, tag_base, queue_depth*ntagged_components);
        struct ahead_sc_slot *sc_base = arena_push_array(a, sc_base, queue_depth*sb_shape->nbranch_slots);
        for (u64 i = 0; i < queue_depth; ++i) {
            q->els[i].tc_lookup = tc_lookup_base- 1;// -1 bias
            q->els[i].idx       = idx_base;
            q->els[i].tag       = tag_base      - 1;// -1 bias
            q->els[i].sc        = sc_base;

            tc_lookup_base  += ntagged_components;
            idx_base        += ncomponents;
            tag_base        += ntagged_components;
            sc_base         += sb_shape->nbranch_slots;
        }
    }
    const u64 nbase_entries     = (1ull << idx_nbits) * nbase_codes;
    const u64 nentries_per_tc   = (1ull << idx_nbits) * ntc_codes;
    const u64 ntc_entries       = ntagged_components*nentries_per_tc;
    tage.base_entries   = arena_push_array(a, tage.base_entries, nbase_entries + ntc_entries);
    tage.tc_entries     = (tage.base_entries + nbase_entries) - nentries_per_tc;    // -1 bias
    {
        struct bb_tage_entry *e = tage.base_entries;
        for (u64 nbase_left = nbase_entries; nbase_left--; ++e)
            e->sc = SC_WT;
            // e->sc = SC_WN;
        for (u64 ntc_left = ntc_entries; ntc_left--; ++e)
            e->ctr= SC3_WT;
    }

    tage.table_mds= arena_push_array(a, tage.table_mds, ncomponents);
    for (u64 ci = 1; ci < ncomponents; ++ci) {
        tage.table_mds[ci] = (struct tage_table_md) {
            .L          = tc_Ls[ci-1],
            .tag_nbits  = idx_nbits, // @Todo: this can be configurable per table/component
            .fi         = 0,
            .ft0        = 0,
            .ft1        = 0
        };
        __Assert(tage.table_mds[ci].tag_nbits >= 2 && tage.table_mds[ci].tag_nbits <= TAG_STORAGE_NBITS); // ft1 width >= 1
    }
    __Assert(tage.table_mds[ncomponents-1].L <= 64); // GH_LEN

    tage.use_alt_on_na  = 0; // weakly prefer
    tage.u_tick         = 0;
    tage.rng            = cfg->tage_cfg.rng_seed;
    tage.nflushes       = 0;

    __Assert(idx_nbits_ge6(idx_nbits));
    tage.sc_setting = cfg->tage_cfg.sc_setting;
    tage.sc = arena_push_array(a, tage.sc, sb_shape->nbranch_slots);
    const u64 nentries_per_sc = (1ull << idx_nbits) * nsc_codes;
    for (u64 i = 0; i < sb_shape->nbranch_slots; ++i)
        tage.sc[i] = sc_init(a, cfg->tage_cfg.sc_setting, nentries_per_sc);

    tage._idx = arena_push_array(a, tage._idx, ncomponents);
    tage._tag = arena_push_array(a, tage._tag, ncomponents);
    tage._lookup_ti_entries = arena_push_array(a, tage._lookup_ti_entries, ncomponents);
    tage._update_ti_entries = arena_push_array(a, tage._update_ti_entries, ncomponents);
    tage._sc_slot_scratch   = arena_push_array(a, tage._sc_slot_scratch, sb_shape->nbranch_slots);
    return tage;
}

// @Idea:
// - outcome continuation cache. cache[hash(pcw, ghr/phr[n:])] -> next few outcomes to avoid reading entire
// possible outcome rectangle for power (c.f. way prediction; read about Cai 2025's approach too)
// @Fixme: from predictor.h, "For ahead, one considers that the bimodal prediction is  obtained during the last cycle"
void ahead_bb_tage_update(struct ahead_bb_tage *t, const struct basic_block_trace *sb_trace, u64 bb_idx)

{
    const struct basic_block *bb = &sb_trace->bbs[bb_idx];

    const struct sub_block_shape *sb_shape = &t->sb_shape;
    const u64 nsb_codes = sb_shape->nbranch_slots + 1;
        // e.g. if nbranch_slots = 3, codes = [0..3], where:
        //  - 0 ≤ i < 3 := exit (take) at branch slot i
        //  - i = 3     := fallthrough
    const u64 base_ahead_ncycles= t->base_ahead_ncycles;
    const u64 tc_ahead_ncycles  = t->tc_ahead_ncycles;
    const u64 sc_ahead_ncycles  = t->sc_ahead_ncycles;
    const u64 max_ahead_ncycles = t->max_ahead_ncycles;
    u64 nbase_codes = 1;
    u64 ntc_codes   = 1;
    u64 nsc_codes   = 1;
    for (u64 i = 0; i < max_ahead_ncycles; ++i) {
        if (i < base_ahead_ncycles) nbase_codes *= nsb_codes;
        if (i < tc_ahead_ncycles)   ntc_codes   *= nsb_codes;
        if (i < sc_ahead_ncycles)   nsc_codes   *= nsb_codes;
    }

    struct ahead_queue *q = &t->q;
    struct ahead_queue_el *pull = &q->els[q->head & mask_from_nbits(q->log2_depth)];

    // @Todo: worthwhile optimizations (slop)
    // - add loop predictor
    // - two allocations per flush: when a flush allocates an entry, also allocate a second one at least two tables higher. A branch that needs long
    // history then gets there in fewer flushes.

    const b8  ends_in_jump   = bb->nbranches && !bb->b_infos[bb->nbranches-1].cond;
    const u64 ncond_branches = bb->nbranches - ends_in_jump; // 0 if the sub-block is empty or only has a jump

    const pc_t entry_pcw = bb->entry_pcw;
    const u64 phr = bb->phr;

    #define USE_HCPRED
    // hcpred defined in Seznec 2024, TAGE an engineering cookbook. Replaces altpred during lookup due to:
    // 1. marginal accuracy improvement
    // 2. (more important) clock period relief; unlike alt_ci, hcpred_ci is independent of provider_ci

    const u64 ncomponents       = t->ntagged_components+1;
    const u64 idx_nbits         = t->idx_nbits;
    const u64 nbase_entries     = (1ull << idx_nbits) * nbase_codes;
    const u64 nentries_per_tc   = (1ull << idx_nbits) * ntc_codes;

    // @Note: Since this is a trace replay we already know the outcomes of future sub-blocks, so we can compute the per-module
    // future full code and push only the single to-be-selected window element. (note that this is a simulator-only performance trick;
    // real HW needs to retain the full window and progressively narrow with every cycle's predicted outcome <if you want to
    // restore on mispredict without cycle penalty you can only narrow by real outcome, which is strictly less restrictive than predicted>)
    {
        u64 base_code   = 0;
        u64 tc_code     = 0;
        u64 sc_code     = 0;
        for (u64 i = bb_idx; i < min(bb_idx + max_ahead_ncycles, sb_trace->nbbs); ++i) {
            const struct basic_block *sb = &sb_trace->bbs[i];
            const b8 exits  = sb->nbranches && sb->b_infos[sb->nbranches-1].take;
            const u64 digit = exits ? sb->nbranches-1 : sb_shape->nbranch_slots;

            if ((i - bb_idx) < base_ahead_ncycles)  base_code   = base_code*nsb_codes   + digit;
            if ((i - bb_idx) < tc_ahead_ncycles)    tc_code     = tc_code*nsb_codes     + digit;
            if ((i - bb_idx) < sc_ahead_ncycles)    sc_code     = sc_code*nsb_codes     + digit;
        }

        struct ahead_queue_el *push_base= &q->els[(q->tail - (max_ahead_ncycles - t->base_ahead_ncycles))   & mask_from_nbits(q->log2_depth)];
        struct ahead_queue_el *push_tc  = &q->els[(q->tail - (max_ahead_ncycles - t->tc_ahead_ncycles))     & mask_from_nbits(q->log2_depth)];
        struct ahead_queue_el *push_sc  = &q->els[(q->tail - (max_ahead_ncycles - t->sc_ahead_ncycles))     & mask_from_nbits(q->log2_depth)];

        tage_compute_idxs_and_tags(
            // in
            entry_pcw, phr, t->path_nbits, t->idx_nbits, ncomponents, t->table_mds,
            // out
            t->_idx, t->_tag
        );

        push_base->idx[0]       = t->_idx[0];
        push_base->base_code    = base_code;
        push_base->base_lookup  = t->base_entries[t->_idx[0]*nbase_codes + base_code];

        for (u64 ci = 1; ci < ncomponents; ++ci) {
            push_tc->idx[ci] = t->_idx[ci];
            push_tc->tc_code = tc_code;
            push_tc->tag[ci] = t->_tag[ci];
            push_tc->tc_lookup[ci] = t->tc_entries[ci*nentries_per_tc + push_tc->idx[ci]*ntc_codes + tc_code];
        }

        if (t->sc_setting >= SC_LOW) {
            const struct sc *hist = &t->sc[0];
            const u64 BHIST     = hist->BrIMLI == 0 ? hist->BBHIST  : ((hist->BBHIST & mask_from_nbits(4)) + (hist->BrIMLI << (idx_nbits - 4))) ^ (hist->BrIMLI >> 4);
            const u64 F_BrIMLI  = hist->BrIMLI == 0 ? phr           : hist->BrIMLI;
            const u64 F_TaIMLI  = (hist->TaIMLI == 0 || hist->TaIMLI == hist->BrIMLI) ? bb->GH : hist->TaIMLI;

            push_sc->sc_code = sc_code;
            for (u64 i = 0; i < sb_shape->nbranch_slots; ++i) {
                const struct sc *sc = &t->sc[i];
                struct ahead_sc_slot *push_sc_slot  = &push_sc->sc[i];

                // @Note: counters (e.g. update_threshold, bias_gen) and small bias tables (e.g. bias_lm, bias_ap, bias_lmap) can be read combinationally

                // lmap_idx (and thus pclmap_idx) will be computed in update where prediction bits are ready (and thus more convenient)
                push_sc_slot->bias_pc_idx       = (entry_pcw            ^ (entry_pcw >> (idx_nbits - 5)))                   & mask_from_nbits(idx_nbits);
                push_sc_slot->bias_FHIST_idx    = (((entry_pcw          ^ (entry_pcw >> (idx_nbits - 3)) ^ hist->FHIST)))   & mask_from_nbits(idx_nbits);
                push_sc_slot->bias_BHIST_idx    = (((entry_pcw          ^ (entry_pcw >> (idx_nbits - 4)) ^ BHIST)))         & mask_from_nbits(idx_nbits);
                push_sc_slot->bias_BrIMLI_idx   = (((entry_pcw          ^ (entry_pcw >> (idx_nbits - 6)) ^ F_BrIMLI)))      & mask_from_nbits(idx_nbits); relies_on(idx_nbits_ge6(idx_nbits));
                push_sc_slot->bias_TaIMLI_idx   = ((((entry_pcw >> 4)   ^ (entry_pcw << (idx_nbits - 4)) ^ F_TaIMLI)))      & mask_from_nbits(idx_nbits);

                // if (t->sc_setting == SC_LOW) {
                //     push_0_slot->bias_gen = sc->bias_gen;
                //     memcpy(push_0_slot->bias_lm, sc->bias_lm, sizeof(push_0_slot->bias_lm));
                //     memcpy(push_0_slot->bias_ap, sc->bias_ap, sizeof(push_0_slot->bias_ap));

                // }

                // memcpy(push_0_slot->bias_lmap, sc->bias_lmap,  sizeof(push_0_slot->bias_lmap));
                push_sc_slot->bias_pc = sc->bias_pc[push_sc_slot->bias_pc_idx*nsc_codes + sc_code];
                for (u64 bank = 0; bank < 4; ++bank)
                    push_sc_slot->bias_pclmap[bank] = sc->bias_pclmap[(push_sc_slot->bias_pc_idx ^ (bank << (idx_nbits - 2)))*nsc_codes + sc_code];

                if (t->sc_setting >= SC_MEDIUM) {
                    push_sc_slot->ii_bias = sc->ii_bias[push_sc_slot->bias_BrIMLI_idx*nsc_codes + sc_code];

                    if (t->sc_setting == SC_HIGH) {
                        push_sc_slot->f_bias = sc->f_bias[push_sc_slot->bias_FHIST_idx*nsc_codes + sc_code];
                        push_sc_slot->b_bias = sc->b_bias[push_sc_slot->bias_BHIST_idx*nsc_codes + sc_code];
                        push_sc_slot->i_bias = sc->i_bias[push_sc_slot->bias_TaIMLI_idx*nsc_codes + sc_code];

                    }
                }
            }
        }

        ++q->tail;
    }

    const u64 used = q->tail - q->head;
    __Assert(used <= (max_ahead_ncycles+1));
    if (used < (max_ahead_ncycles+1))
        goto UPDATE_HISTORY;

    ++q->head;

    if (ncond_branches == 0)
        goto UPDATE_HISTORY; // nothing to predict or train
    const struct branch_info *last_cond_branch = &bb->b_infos[ncond_branches-1];
    const pc_t last_cond_branch_woff = last_cond_branch->pcw & mask_from_nbits(sb_shape->align_nbits);
    const b8 take = last_cond_branch->take;

    // end_pcw :=
    // if (predict exit at or before last insn in line), pcw of predicted exit
    // else (fallthrough), sentinel (pcw of first insn of contiguously next line)
    // @Note: if predicted exit is not actually a branch in BTB (could happen due to multiple
    // lines aliasing to same TAGE entry), it will be treated as fallthrough
    const pc_t line_pcw     = entry_pcw & ~mask_from_nbits(sb_shape->align_nbits);
    const pc_t next_line_pcw= line_pcw + (1 << sb_shape->align_nbits);
    const pc_t real_end_pcw = take ? last_cond_branch->pcw : next_line_pcw;

    t->_lookup_ti_entries[0] = &pull->base_lookup;
    t->_update_ti_entries[0] = &t->base_entries[pull->idx[0]*nbase_codes + pull->base_code];

    for (u64 ci = 1; ci < ncomponents; ++ci) {
        t->_lookup_ti_entries[ci] = &pull->tc_lookup[ci];
        t->_update_ti_entries[ci] = &t->tc_entries  [ci*nentries_per_tc + pull->idx[ci]*ntc_codes + pull->tc_code];
    }

    struct bb_tage_entry **lookup_ti_entries = t->_lookup_ti_entries;
    struct bb_tage_entry **update_ti_entries = t->_update_ti_entries;

    struct sc_slot_scratch *sc_slot_scratch = t->_sc_slot_scratch;
    b8 sc_low_right = 0;
    b8 sc_all_right = 0;

    // 1. lookup phase
    {
        u64 provider_ci = 0;
        u64 alt_ci      = 0;
#ifdef USE_HCPRED
        u64 hcpred_ci   = 0;
#endif
        for (u64 ci = ncomponents-1; ci >= 1; --ci) {
            const struct bb_tage_entry *e = lookup_ti_entries[ci];
            if (e->vld && pull->tag[ci] == e->tag) {
                // hit
                if (provider_ci && !alt_ci)
                    alt_ci = ci;
                if (!provider_ci)
                    provider_ci = ci;
#ifdef USE_HCPRED
                if (!hcpred_ci && !sc3_weak(e->ctr))
                    hcpred_ci = ci;
#endif
            }
        }

        struct bb_tage_entry *alt_e        = lookup_ti_entries[alt_ci];
        struct bb_tage_entry *provider_e   = lookup_ti_entries[provider_ci];

        const u8 base_sc    = lookup_ti_entries[0]->sc;
        const b8 base_pred  = scn_take(base_sc, 2);

        const pc_t provider_woff= provider_e->woff;
        const b8 provider_pred  = provider_ci ? scn_take(provider_e->ctr, 3) : base_pred;
        const b8 is_provider_na = provider_ci ? (provider_e->u == 0) && sc3_weak(provider_e->ctr) : 0; // na := newly allocated

        const pc_t alt_woff = alt_e->woff;
        const b8 alt_pred   = alt_ci ? scn_take(alt_e->ctr, 3) : base_pred;
        const b8 alt_over_na= sscn_take(t->use_alt_on_na);
#ifdef USE_HCPRED
        const pc_t hcpred_woff  = lookup_ti_entries[hcpred_ci]->woff;
        const b8 hcpred_pred    = hcpred_ci ? scn_take(lookup_ti_entries[hcpred_ci]->ctr, 3) : base_pred;
        const pc_t pred_woff= (is_provider_na && alt_over_na) ? hcpred_woff : provider_woff;
        const b8 pred       = (is_provider_na && alt_over_na) ? hcpred_pred : provider_pred;
#else
        const pc_t pred_woff= (is_provider_na && alt_over_na) ? alt_woff : provider_woff;
        const b8 pred       = (is_provider_na && alt_over_na) ? alt_pred : provider_pred;
#endif

        // check prediction
        pc_t pred_end_pcw       = next_line_pcw;
        pc_t provider_end_pcw   = next_line_pcw;
        pc_t alt_end_pcw        = next_line_pcw;
#ifdef USE_HCPRED
        pc_t hcpred_end_pcw     = next_line_pcw;
#endif
        for (u64 i = 0; i < ncond_branches; ++i) {
            // searching the (perfect) "BTB" for the supposed predicted exit
            const pc_t pcw = bb->b_infos[i].pcw;
            if (pred            && (pcw == (line_pcw + pred_woff))      ) pred_end_pcw      = pcw;
            if (provider_pred   && (pcw == (line_pcw + provider_woff))  ) provider_end_pcw  = pcw;
            if (alt_pred        && (pcw == (line_pcw + alt_woff))       ) alt_end_pcw       = pcw;
#ifdef USE_HCPRED
            if (hcpred_pred     && (pcw == (line_pcw + hcpred_woff))    ) hcpred_end_pcw    = pcw;
#endif
        }

        if (t->sc_setting >= SC_LOW) {
            // TAGE's opinion on a slot: not-taken before its exit, taken at its exit, none (conf 0) after its exit.
            // Exit at the lowest slot whose final direction is taken
            const u8 tage_conf = provider_ci
                ?    (llabs(2 * ((i64)provider_e->ctr - 4) + 1)) >> 1
                : 3*((llabs(2 * ((i64)provider_e->sc  - 2) + 1)) >> 1);
            pc_t sc_low_end_pcw = next_line_pcw;
            pc_t sc_all_end_pcw = next_line_pcw;
            pred_end_pcw        = next_line_pcw; // @Fixme: re-use of variable questionable

            for (u64 i = ncond_branches; i--;) { // highest slot first, so the lowest taken slot has the last word
                const struct sc *sc             = &t->sc[i];
                const struct ahead_sc_slot *slot= &pull->sc[i];
                struct sc_slot_scratch *scratch = &sc_slot_scratch[i];

                const pc_t pcw              = bb->b_infos[i].pcw;
                const b8 slot_provider_pred = pcw == provider_end_pcw;
                const b8 slot_hcpred_pred   = pcw == hcpred_end_pcw;

                scratch->hcpred_pred    = slot_hcpred_pred;
                scratch->provider_pred  = slot_provider_pred;
                scratch->bias_lmap_idx  = slot_provider_pred | (slot_hcpred_pred << 1);  // 0..3
                scratch->bias_pclmap_idx= slot->bias_pc_idx ^ (scratch->bias_lmap_idx << (idx_nbits - 2));

                i64 sc_sum = 0;
                if (t->sc_setting == SC_LOW) {
                    sc_sum += incval(sc->bias_gen);
                    sc_sum += incval(sc->bias_lm[slot_provider_pred]);
                    sc_sum += incval(sc->bias_ap[slot_hcpred_pred]);

                }

                sc_sum += incval(sc->bias_lmap[scratch->bias_lmap_idx]);
                sc_sum += incval(slot->bias_pc)*2;
                sc_sum += incval(slot->bias_pclmap[scratch->bias_lmap_idx]);
                const b8 sc_low_sum_pred = sc_sum >= 0;

                if (t->sc_setting >= SC_MEDIUM) {
                    i64 sum_full = 0;
                    sum_full += incval(slot->ii_bias);

                    if (t->sc_setting == SC_HIGH) {
                        sum_full += incval(slot->f_bias);
                        sum_full += incval(slot->b_bias);
                        sum_full += incval(slot->i_bias);

                    }

                    sc_sum += 2*sum_full;
                }
                scratch->sc_all_sum_pred= sc_sum >= 0;
                scratch->sc_sum         = sc_sum;

                const u8 slot_tage_conf = pcw > provider_end_pcw ? 0 : tage_conf;
                    // tage only predicts the exit (exit slot explicitly predicted take; all branch slots before exit implicitly predicted not-take),
                    // so it must be unconfident for any other slot after the exit
                const b8 slot_pred = (slot_tage_conf != 3) || (llabs(sc_sum) >= sc->update_threshold/2) ? scratch->sc_all_sum_pred : slot_provider_pred;
                if (sc_low_sum_pred)            sc_low_end_pcw  = pcw;
                if (scratch->sc_all_sum_pred)   sc_all_end_pcw  = pcw;
                if (slot_pred)                  pred_end_pcw    = pcw;
            }
            sc_low_right = sc_low_end_pcw == real_end_pcw;
            sc_all_right = sc_all_end_pcw == real_end_pcw;
        }

        const b8 pred_right       = pred_end_pcw      == real_end_pcw;
        t->nflushes += !pred_right;

        if (pred_end_pcw < real_end_pcw) {
            // @Fixme: copied straight from bb_tage. The fallback guesses should be overriden by SC when applicable.

            // exit_unknown_continue flush:
            // @Note: TAGE predicted "exit at X", but X resolved not-taken and this bb has at least one more conditional branch.
            // The CPU resumes fetch at X+1 but does not yet know–– even with a perfect BTB, which only gives positions––
            // whether a later branch Y is the exit, or whether the bb any exit at all.
            //
            // Hardware updates TAGE for this bb only as soon as its exit conditions are known:
            // 1. Y, the first taken branch after X, resolves (exit at Y), or
            // 2. no exit: every remaining conditional branch in the bb resolves not-taken.
            // @Note: In practice, an update will be held in the BPU update queue until the exit conditions are known.
            //
            // Meanwhile, a recovery policy must guess the current line's exit conditions to direct the resumed fetch.
            // - this guess can be generated without consulting TAGE again for this line).
            // - the prediction generated by the recovery policy does not train the BPU; no counter, u, allocation, use_alt_on_na or history update.
            //
            // Q1: Why not immediately push an incomplete-info update indexed at hash(entry pcw X+1, history) to BTB/TAGE?
            // A1: @Definition: A canonical sub-block is a sub-block whose entry address is used under perfect prediction (or
            // a member of the set of sub-blocks obtained by breaking up the executed branch trace left->to->right greedily according
            // to the sub-block's two rules).
            //
            // Since, when TAGE learns to predict this bb accurately control flow will never enter at X+1, the X+1-keyed entry
            // will be non-canonical (i.e. useless i.e. pollution). The sub-block must still be trained once, when its real exit
            // is known (using the original lookup).
            //
            // Q2: Why no need to lookup this bb in TAGE again during recovery?
            // A: entry_pcw / ghr / phr have not changed (they only update after a full canonical sub-block), so another lookup
            // would just yield the same provider and spurious early exit.

            // recovery policy 1: predict fallthrough (naive)
            // t->nflushes += take; // Y's flush, if Y exists. X's flush is already counted by !pred_right

            // recovery policy 2:
            // Let S := {c \in {provider, hcpred, and alt} | c did not predict taken at or before X (since X's flush just proved them wrong)}
            // 1. If S is nonempty with longest-history member m:
            // a) if m predicts an exit after X, predict exit there
            // b) else (m predicts not-taken), predict fallthrough if m's ctr/sc is not weak
            // 2. otherwise, predict exit at the first branch after X in the block whose target is backward (exploit loops)
            // 3. if none exists, predict fallthrough
            // 4. if the exit condition is still not known repeat at 1.

            const b8 base_weak      = (base_sc == SC_WN) || (base_sc == SC_WT);
            const b8 provider_weak  = provider_ci   ? sc3_weak(provider_e->ctr) : base_weak;
            const b8 alt_weak       = alt_ci        ? sc3_weak(alt_e->ctr)      : base_weak;

            pc_t guess_end_pcw = pred_end_pcw;
            do {
                const pc_t x_pcw = guess_end_pcw;
                b8 guess_backward = 1; // S is empty, or m is a weak not-taken
                guess_end_pcw = next_line_pcw;// 3.

                // 1. shortest history first, so the longest member of S has the last word
#ifdef USE_HCPRED
                if (hcpred_end_pcw > x_pcw) {
                    guess_end_pcw   = hcpred_end_pcw;
                    guess_backward  = !hcpred_pred && !hcpred_ci && base_weak; // only the base can be weak
                }
#endif
                if (alt_end_pcw > x_pcw) {
                    guess_end_pcw   = alt_end_pcw;
                    guess_backward  = !alt_pred && alt_weak;
                }
                if (provider_end_pcw > x_pcw) {
                    guess_end_pcw   = provider_end_pcw;
                    guess_backward  = !provider_pred && provider_weak;
                }

                // 2.
                if (guess_backward) {
                    for (u64 i = 0; i < ncond_branches; ++i) {
                        const struct branch_info *b_info = &bb->b_infos[i];
                        if (b_info->pcw > x_pcw && b_info->targetw <= b_info->pcw) {
                            guess_end_pcw = b_info->pcw;
                            break;
                        }
                    }
                }

                t->nflushes += guess_end_pcw != real_end_pcw;
            } while (guess_end_pcw < real_end_pcw); // 4.
        }
    }

    // 2. update phase
    {
        u64 provider_ci = 0;
        u64 alt_ci      = 0;
#ifdef USE_HCPRED
        u64 hcpred_ci   = 0;
#endif
        for (u64 ci = ncomponents-1; ci >= 1; --ci) {
            const struct bb_tage_entry *e = update_ti_entries[ci];
            if (e->vld && pull->tag[ci] == e->tag) {
                // hit
                if (provider_ci && !alt_ci)
                    alt_ci = ci;
                if (!provider_ci)
                    provider_ci = ci;
#ifdef USE_HCPRED
                if (!hcpred_ci && !sc3_weak(e->ctr))
                    hcpred_ci = ci;
#endif
            }
        }

        struct bb_tage_entry *alt_e       = update_ti_entries[alt_ci];
        struct bb_tage_entry *provider_e  = update_ti_entries[provider_ci];

        const u8 base_sc    = update_ti_entries[0]->sc;
        const u8 base_pred  = scn_take(base_sc, 2);

        const pc_t provider_woff= provider_e->woff;
        const b8 provider_pred  = provider_ci ? scn_take(provider_e->ctr, 3) : base_pred;
        const b8 is_provider_na = provider_ci ? (provider_e->u == 0) && sc3_weak(provider_e->ctr) : 0; // na := newly allocated

        const pc_t alt_woff = alt_e->woff;
        const b8 alt_pred   = alt_ci ? scn_take(alt_e->ctr, 3) : base_pred;
        const b8 alt_over_na= sscn_take(t->use_alt_on_na);
#ifdef USE_HCPRED
        const pc_t hcpred_woff  = update_ti_entries[hcpred_ci]->woff;
        const b8 hcpred_pred    = hcpred_ci ? scn_take(update_ti_entries[hcpred_ci]->ctr, 3) : base_pred;
        const pc_t pred_woff= (is_provider_na && alt_over_na) ? hcpred_woff : provider_woff;
        const b8 pred       = (is_provider_na && alt_over_na) ? hcpred_pred : provider_pred;
#else
        const pc_t pred_woff= (is_provider_na && alt_over_na) ? alt_woff : provider_woff;
        const b8 pred       = (is_provider_na && alt_over_na) ? alt_pred : provider_pred;
#endif

        pc_t pred_end_pcw    = next_line_pcw;
        pc_t provider_end_pcw= next_line_pcw;
        pc_t alt_end_pcw     = next_line_pcw;
#ifdef USE_HCPRED
        pc_t hcpred_end_pcw  = next_line_pcw;
#endif
        for (u64 i = 0; i < ncond_branches; ++i) {
            // searching the (perfect) "BTB" for the supposed predicted exit
            const pc_t pcw = bb->b_infos[i].pcw;
            if (pred            && (pcw == (line_pcw + pred_woff))      ) pred_end_pcw      = pcw;
            if (provider_pred   && (pcw == (line_pcw + provider_woff))  ) provider_end_pcw  = pcw;
            if (alt_pred        && (pcw == (line_pcw + alt_woff))       ) alt_end_pcw       = pcw;
#ifdef USE_HCPRED
            if (hcpred_pred     && (pcw == (line_pcw + hcpred_woff))    ) hcpred_end_pcw    = pcw;
#endif
        }

        const b8 pred_right      = pred_end_pcw      == real_end_pcw;
        const b8 provider_right  = provider_end_pcw  == real_end_pcw;
        const b8 alt_right       = alt_end_pcw       == real_end_pcw;
#ifdef USE_HCPRED
        const b8 hcpred_right    = hcpred_end_pcw    == real_end_pcw;
#endif

        // update sc: every executed slot trains with its own direction
        if (t->sc_setting >= SC_LOW) {
            for (u64 i = 0; i < ncond_branches; ++i) {
                struct sc_slot_scratch *scratch = &sc_slot_scratch[i];
                struct sc *sc = &t->sc[i];
                const struct ahead_sc_slot *slot = &pull->sc[i];
                const b8 take_i = bb->b_infos[i].take;

                if ((scratch->sc_all_sum_pred != take_i) || (llabs(scratch->sc_sum) < sc->update_threshold)) {
                    scn_update(sc->update_threshold, WIDTHRES, scratch->sc_all_sum_pred != take_i);

                    if (t->sc_setting == SC_LOW) {
                        sscn_update(sc->bias_gen,                       PERCWIDTH, take_i);
                        sscn_update(sc->bias_lm[scratch->provider_pred],PERCWIDTH, take_i);
                        sscn_update(sc->bias_ap[scratch->hcpred_pred],  PERCWIDTH, take_i);
                    }

                    sscn_update(sc->bias_lmap[scratch->bias_lmap_idx],                                  PERCWIDTH, take_i);
                    sscn_update(sc->bias_pc[slot->bias_pc_idx*nsc_codes + pull->sc_code],               PERCWIDTH, take_i);
                    sscn_update(sc->bias_pclmap[scratch->bias_pclmap_idx*nsc_codes + pull->sc_code],    PERCWIDTH, take_i);

                    if (t->sc_setting >= SC_MEDIUM) {
                        sscn_update(sc->ii_bias[slot->bias_BrIMLI_idx*nsc_codes + pull->sc_code],       PERCWIDTH, take_i);
                        if (t->sc_setting == SC_HIGH) {
                            sscn_update(sc->f_bias[slot->bias_FHIST_idx*nsc_codes + pull->sc_code],     PERCWIDTH, take_i);
                            sscn_update(sc->b_bias[slot->bias_BHIST_idx*nsc_codes + pull->sc_code],     PERCWIDTH, take_i);
                            sscn_update(sc->i_bias[slot->bias_TaIMLI_idx*nsc_codes + pull->sc_code],    PERCWIDTH, take_i);
                        }
                    }
                }
            }
        }

        // update provider
        if (provider_right) {
            // reinforce (toward the edge)
            if (provider_ci)    provider_e->ctr = scn_next(provider_e->ctr, 3, provider_pred);
            else                provider_e->sc  = scn_next(provider_e->sc,  2, provider_pred);

        } else {
            const b8 is_exit_confidence_weak = provider_ci ? sc3_weak(provider_e->ctr) : (provider_e->sc == SC_WN) || (provider_e->sc == SC_WT);

            if (is_exit_confidence_weak) {
                // initialize at middle
                if (provider_ci)provider_e->ctr = take ? SC3_WT : SC3_WN;
                else            provider_e->sc  = take ? SC_WT  : SC_WN;
                provider_e->woff = last_cond_branch_woff;

            } else {
                // curtail (toward the middle)
                if (provider_ci)provider_e->ctr = scn_next(provider_e->ctr, 3, !provider_pred);
                else            provider_e->sc  = scn_next(provider_e->sc,  2, !provider_pred);
            }
        }

#ifdef USE_HCPRED
        if (provider_right != alt_right) {
            if (t->sc_setting == SC_NONE) {
                provider_e->u = scn_next(provider_e->u, 2, provider_right);
            } else {
                if (provider_right || sc_all_right) {
                    provider_e->u = scn_next(provider_e->u, 2, provider_right);
                }
            }
        }

        if ((hcpred_right != provider_right) && is_provider_na)
            t->use_alt_on_na = sscn_next(t->use_alt_on_na, 4, hcpred_right);
#else
        if (pred_right != alt_right)
            provider_e->u = scn_next(provider_e->u, 2, pred_right);

        if ((alt_right != provider_right) && is_provider_na)
            t->use_alt_on_na = sscn_next(t->use_alt_on_na, 4, alt_right);
#endif

        const b8 alloc = t->sc_setting == SC_NONE
            ? !provider_right && !pred_right    && (provider_ci < (ncomponents-1))
            : !provider_right && !sc_low_right  && (provider_ci < (ncomponents-1));

        if (alloc) {
            const u64 start_ci = provider_ci + 1;

            u64 alloc_ci;
            {
                u64 useless_mask= 0; relies_on(mask_fits_u64(ncomponents)); // rely on assumption
                for (u64 ci = start_ci; ci < ncomponents; ++ci)
                    useless_mask |= ((u64) (update_ti_entries[ci]->u == 0)) << ci;
                u64 kept_useless_mask = t->rng & useless_mask;
                xorshift64(&t->rng);

                // (B) Avoiding ping-phenomenon:
                // every set bit needs all lower bits unset for ctzll reach it, making ctzll a probability halving search
                alloc_ci =  kept_useless_mask   ? __builtin_ctzll(kept_useless_mask):
                            useless_mask        ? __builtin_ctzll(useless_mask)     :
                            0;
            }

            if (alloc_ci) {
                *update_ti_entries[alloc_ci] = (struct bb_tage_entry) {
                    .tag    = pull->tag[alloc_ci],
                    .woff   = last_cond_branch_woff,
                    .ctr    = take ? SC3_WT : SC3_WN,
                    .u      = 0, // strong not useful
                    .vld    = 1
                };

            } else {
                // base predictor is never allocated, so ci == 0 means not found
                for (u64 ci = start_ci; ci < ncomponents; ++ci)
                    --update_ti_entries[ci]->u;
            }
        }
    }

    for (u64 i = 0; i < ncond_branches; ++i) {
        // periodic u reset (@Note: no effect on accuracy on course workloads; consider dropping)
        if (++t->u_tick % t->u_reset_period == 0) {
            // alternatingly every period, clear MSB or clear LSB
            u8 keep = ((t->u_tick / t->u_reset_period) & 1) ? 0b01 : 0b10;
            for (u64 e = 0; e < (nbase_entries + t->ntagged_components*nentries_per_tc); ++e)
                t->base_entries[e].u &= keep;
        }
    }

UPDATE_HISTORY:;
    // folded histories: shift in `take`, shift out the bit at age L-1
    u64 ghr = bb->ghr;
    for (u64 i = 0; i < bb->nbranches; ++i) {
        const b8 take_i = bb->b_infos[i].take;
        for (u64 ci = 1; ci < ncomponents; ++ci) {
            struct tage_table_md *ti = &t->table_mds[ci];
            u64 L   = ti->L;
            u64 T   = ti->tag_nbits;
            b8  out = (ghr >> (L-1)) & 1;
            ti->fi  = update_fh(ti->fi,  idx_nbits, (L-1) % idx_nbits,  take_i, out);
            ti->ft0 = update_fh(ti->ft0, T,         (L-1) % T,          take_i, out);
            ti->ft1 = update_fh(ti->ft1, T-1,       (L-1) % (T-1),      take_i, out);
        }

        update_ghr(&ghr, take_i);

        // same as tage_update
        struct sc *sc       = &t->sc[0];
        const u64 pcw       = bb->b_infos[i].pcw;
        const u64 targetw   = bb->b_infos[i].targetw;
        const u64 imli_max  = mask_from_nbits(idx_nbits);
        if (take_i && targetw > pcw)
            sc->FHIST = (sc->FHIST << 3) ^ targetw ^ (pcw << 1);
        if (!bb->b_infos[i].jalr && take_i && targetw < pcw) {
            const u64 target_region = targetw  >> SC_REGION_NBITS;
            const u64 pc_region     = pcw      >> SC_REGION_NBITS;

            if (target_region == sc->LastBack) {
                sc->TaIMLI += sc->TaIMLI < imli_max;
            } else {
                sc->BBHIST = (sc->BBHIST << 1) ^ sc->LastBack;
                sc->TaIMLI = 0;
            }
            if (pc_region == sc->LastBackPC) {
                sc->BrIMLI += sc->BrIMLI < imli_max;
            } else {
                sc->BBHIST = (sc->BBHIST << 1) ^ sc->LastBackPC;
                sc->BrIMLI = 0;
            }
            sc->LastBack    = target_region;
            sc->LastBackPC  = pc_region;
        }
    }

    #undef USE_HCPRED
}

struct branch_trace {
    struct branch_info *b_infos;
    u64 nbranches;
    pc_t start_pcw; // pcw of first instruction executed (inclusive bound)
    pc_t next_pcw;  // pcw of the next instruction that would have executed (exclusive bound)
                    // if -c terminated on a taken branch, next_pcw is the branch's targetw. else last executed insn's pcw + 1
        // start_pcw ... branch_0 ... branch_1 ... branch_{nbranches-1} ... next_pcw
        // every "..." is a contiguous run of instructions
        // we need start_pcw and next_pcw to act as logical branches to delimit the edge runs
};

// @Todo: need to audit
struct basic_block_trace write_bb_trace(
    struct arena *a,
    const struct branch_trace *trace,
    const struct sub_block_shape *sb_shape
)
{
    const struct branch_info *b_infos = trace->b_infos;
    u64 nb_infos = trace->nbranches;

    static const struct sub_block_shape full_bb_shape = {
        .align_nbits    = PCW_NBITS,
        .nbranch_slots  = UINT64_MAX
    };

    struct basic_block *bbs = arena_align(a, __alignof__(*bbs));
    u64 nbbs = 0;

    if (!sb_shape) {
        // no sub-block constraints, just walk full bbs
        sb_shape = &full_bb_shape;
    }

    const pc_t align_mask = mask_from_nbits(sb_shape->align_nbits);
    struct basic_block open = {
        .entry_pcw  = trace->start_pcw,
        .b_infos    = b_infos
    };
    pc_t curr_line_pcw = trace->start_pcw & ~align_mask;
    u64 ghr = 0;
    u64 phr = 0;
    u64 GH  = 0;

    for (u64 i = 0; i < nb_infos; ++i) {
        const struct branch_info *b_info = &b_infos[i];

        // 1. close blocks that cannot hold b_info (ghr/phr exclude b_info)
        // sub-block rule 1 (line boundary): close the open sub-block, then every branch-less line before this branch
        while (curr_line_pcw != (b_info->pcw & ~align_mask)) {
            open.next_pcw = curr_line_pcw + (align_mask + 1);
            *(struct basic_block *)arena_push_one(a, bbs) = open;
            ++nbbs;

            curr_line_pcw += align_mask + 1;
            open = (struct basic_block) {
                .entry_pcw  = curr_line_pcw,
                .nbranches  = 0,
                .b_infos    = b_info,
                .ghr        = ghr,
                .phr        = phr,
                .GH         = GH
            };
        }

        // sub-block rule 2 (slots full)
        if (open.nbranches >= sb_shape->nbranch_slots) {
            open.next_pcw = b_info->pcw;
            *(struct basic_block *)arena_push_one(a, bbs) = open;
            ++nbbs;

            open = (struct basic_block) {
                .entry_pcw  = b_info->pcw,
                .nbranches  = 0,
                .b_infos    = b_info,
                .ghr        = ghr,
                .phr        = phr,
                .GH         = GH
            };
        }

        // 2. add b_info to the open block, then to the history
        ++open.nbranches; // an uncond takes a slot too
        update_ghr(&ghr, b_info->take);
        update_phr(&phr, b_info->pcw, b_info->targetw, b_info->take);
        update_GH(&GH, b_info->pcw, b_info->targetw, b_info->take);

        // 3. a taken b_info ends its block; the next starts at the target (ghr/phr include b_info)
        if (b_info->take) {
            open.next_pcw = b_info->pcw + 1; // @Todo: relies_on to ensure pcw does not overflow to 0
            *(struct basic_block *)arena_push_one(a, bbs) = open;
            ++nbbs;

            open = (struct basic_block) {
                .entry_pcw  = b_info->targetw,
                .nbranches  = 0,
                .b_infos    = b_info + 1,
                .ghr        = ghr,
                .phr        = phr,
                .GH         = GH
            };
            curr_line_pcw = b_info->targetw & ~align_mask;
        }
    }

    // the last sequential run: [open.entry_pcw, next_pcw), possibly empty
    while (open.entry_pcw < trace->next_pcw) {
        open.next_pcw = min(curr_line_pcw + (align_mask + 1), trace->next_pcw);
        *(struct basic_block *)arena_push_one(a, bbs) = open;
        ++nbbs;

        curr_line_pcw += align_mask + 1;
        open = (struct basic_block) {
            .entry_pcw  = curr_line_pcw,
            .nbranches  = 0,
            .b_infos    = b_infos + nb_infos,
            .ghr        = ghr,
            .phr        = phr,
            .GH         = GH
        };
    }

    return (struct basic_block_trace) {.bbs=bbs, .nbbs=nbbs};
}

struct stats {
    f64 mean;
    f64 stdev;
    f64 sem;
};

static struct stats stats_from_u64s(const u64 *xs, u64 n)
{
    __Assert(n > 0);

    f64 mean = 0;
    for (u64 i = 0; i < n; ++i)
        mean += (f64)xs[i];
    mean /= (f64)n;

    f64 ss = 0;
    for (u64 i = 0; i < n; ++i) {
        const f64 d = (f64)xs[i] - mean;
        ss += d*d;
    }

    const f64 stdev = __builtin_sqrt(ss / (f64)(n - 1));
    return (struct stats) {
        .mean   = mean,
        .stdev  = stdev,
        .sem    = stdev / __builtin_sqrt((f64)n)
    };
}


#define CACHE_LINE 128
struct barrier {
    _Alignas(CACHE_LINE) u64 count;
    _Alignas(CACHE_LINE) b8  sense;
    u64 nthreads;
};

struct barrier barrier_init(u64 nthreads)
{
    return (struct barrier) {
        .count      = nthreads,
        .sense      = 0,
        .nthreads   = nthreads
    };
}

// static inline cpu_relax
static inline void cpu_relax(void)
{
#if defined(__x86_64__)
    __asm__ volatile("pause");
#elif defined(__aarch64__)
    __asm__ volatile("isb");
#endif
}

static inline u64 atomic_fetch_and_increment(u64 *p)
{
    // return __atomic_add_fetch(p, 1, __ATOMIC_ACQ_REL) - 1;
    return __atomic_fetch_add(p, 1, __ATOMIC_ACQ_REL);
}

void barrier_sync(struct barrier *b, b8 *local_sense)
{
    const b8 sense = !*local_sense;
    *local_sense = sense;

    if (__atomic_sub_fetch(&b->count, 1, __ATOMIC_ACQ_REL) == 0) {
        __atomic_store_n(&b->count, b->nthreads,__ATOMIC_RELAXED);
        __atomic_store_n(&b->sense, sense,      __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&b->sense, __ATOMIC_ACQUIRE) != sense)
            cpu_relax();
    }
}

static struct shared_context {
    int     argc;
    char    **argv;
    u64     nthreads;

    struct barrier b;
} g;

// int main(int argc, char **argv)
void *thread_main(void *param_thread_id)
{
    const u64 thread_id = (u64)param_thread_id;
    int argc    = g.argc;
    char **argv = g.argv;

    struct arena *persist   = arena_alloc(64*GB, 1*MB);
    // struct arena *temp      = arena_alloc(64*GB, 1*MB);
    b8 local_sense = 0;

    static u64 always_take_nflushes;
    static u64 always_ntake_nflushes;
    static struct bimodal bimodal;
    static struct gshare gshare_classic;
    static struct gshare gshare_fold;
    static struct btb btb;

    static struct cpu cpu;
    static struct trace_info *t_infos;
    static struct branch_trace branch_trace;
    static struct sub_block_shape sb_64B3S;
    static struct basic_block_trace sb_64B3S_trace;

    if (thread_id == 0) {
        // >> PHASE 1: collect traces
        const pc_t start_pcw = 0;
        cpu = (struct cpu) {0};
        u64 max_ninsns = UINT64_MAX;
        {
            cpu.pc  = baddr_from_waddr(start_pcw);
            cpu.mem = arena_push_array(persist, cpu.mem, BIN_NBYTES);
            cpu.mem_origin_insn_id = arena_push_array(persist, cpu.mem_origin_insn_id, BIN_NBYTES);
            FILE *bin_file = NULL;
            char **tmp_argv = argv + 1;
            u64 tmp_argc    = argc - 1;
            for (u64 i = 0; i < tmp_argc; i += 2) {
                if (!strcmp(tmp_argv[i], "-f")) bin_file = fopen(tmp_argv[i+1], "rb");
                if (!strcmp(tmp_argv[i], "-c")) max_ninsns = strtoull(tmp_argv[i+1], NULL, 10);
            }
            __Assert(bin_file);
            fseek(bin_file, 0L, SEEK_END);
            __Assert(ftell(bin_file) == BIN_NBYTES);
            rewind(bin_file);
            __Assert(fread(cpu.mem, sizeof(*cpu.mem), BIN_NBYTES, bin_file) == BIN_NBYTES);
        }

        // @Consider initializing t_infos as hash(pcw) to conserve memory
        t_infos = arena_push_array(persist, t_infos, BIN_NWORDS);
        // u64 *branches_seen          = bitvector_push(persist, div_rup(BIN_NWORDS, 64)); // branches encountered in execution so far; bitvector indexed by word
        // u64 ncold_target_misses     = 0;

        branch_trace = (struct branch_trace) {
            .b_infos    = arena_align(persist, __alignof__(*branch_trace.b_infos)),
            .nbranches  = 0
        };

        /* @WARNING: do not allocate to persist until the step loop ends */

        branch_trace.start_pcw = waddr_from_baddr(cpu.pc);
        for (struct insn_info insn_info; cpu.ninsns < max_ninsns && !cpu.halt;) {
            step(&cpu, &insn_info);

            const pc_t pcw      = insn_info.pcw;
            const u64 insn_id   = insn_info.insn_id;
            struct trace_info *t= &t_infos[pcw];

            if (t->first_exec_insn_id == 0)
                t->first_exec_insn_id = insn_id;
            ++t->nexecs;

            t->is_branch = insn_info.is_branch;
            if (insn_info.is_branch) {
                const struct insn_info_branch *insn_info_b = &insn_info.branch;
                t->branch.cond      = insn_info_b->cond;
                t->branch.jalr      = insn_info_b->jalr;
                t->branch.hint_ret  = insn_info_b->hint_ret;
                t->branch.hint_call = insn_info_b->hint_call;

                if (insn_info_b->take) {
                    if (t->branch.ntakes == 0) {
                        t->branch.first_take_idx        = branch_trace.nbranches;
                        t->branch.first_taken_targetw   = insn_info_b->targetw;
                    } else {
                        t->branch.taken_targetw_ever_changed |= (insn_info_b->targetw != t->branch.first_taken_targetw);
                    }

                    t->branch.ntakes += insn_info_b->take;

                }

                // if (b_info->take && !bitvector_qry(branches_seen, b_info->pcw)) {
                //     bitvector_set(branches_seen, b_info->pcw);
                //     ++ncold_target_misses;
                // }

                *(struct branch_info *)arena_push_one(persist, branch_trace.b_infos) = (struct branch_info) {
                    .pcw        = pcw,
                    .targetw    = insn_info_b->targetw,
                    .take       = insn_info_b->take,
                    .cond       = insn_info_b->cond,
                    .jalr       = insn_info_b->jalr,
                    .hint_ret   = insn_info_b->hint_ret,
                    .hint_call  = insn_info_b->hint_call
                };
                ++branch_trace.nbranches;
            }
        }
        branch_trace.next_pcw = waddr_from_baddr(cpu.pc);

        {
            // belady cache replacement for icache

            // - word-indexed data cache to store more scattered accesses (unsure if keep icache at dw-indexed)
            // - (novelty?): load balancing across reuse windows (pull line prefetches and dirty line writebacks into earlier,
            // less-busier windows, even ahead of prefetch distance)
            // - see if Belady access patterns repeat
            // - compare against NRU, LRU etc.

            struct arena_mark snap = arena_snap(persist);

            const struct sub_block_shape sb_cache_line = {
                .align_nbits    = 1, // double-word, log2(8B / (4B/word)) = 1
                .nbranch_slots  = UINT64_MAX
            };

            struct basic_block_trace icache_line_access_trace = write_bb_trace(persist, &branch_trace, &sb_cache_line);
            const struct basic_block *bbs = icache_line_access_trace.bbs;
            const u64 nbbs = icache_line_access_trace.nbbs;

            u64 *next_from_dw = arena_push_array(persist, next_from_dw, BIN_NDWORDS);
            u64 *next = arena_push_array(persist, next, nbbs);
            for (u64 i = 0; i < BIN_NDWORDS; ++i)
                next_from_dw[i] = UINT64_MAX;

            u64 _ninsns_sanity_check = 0;
            for (u64 i = 0; i < nbbs; ++i) {
                const u64 bb_idx = nbbs-1 - i;
                const pc_t dw = dwaddr_from_waddr(bbs[bb_idx].entry_pcw);

                next[bb_idx] = next_from_dw[dw];
                next_from_dw[dw] = bb_idx;
                _ninsns_sanity_check += bbs[bb_idx].next_pcw - bbs[bb_idx].entry_pcw;
            }
            __Assert(cpu.ninsns == _ninsns_sanity_check);

            u64 *dw_accessed = bitvector_push(persist, div_rup(BIN_NDWORDS, 64));
            u64 ncold_misses = 0;
            u64 ninsns_from_cold_misses = 0;
            for (u64 bb_idx = 0; bb_idx < nbbs; ++bb_idx) {
                const pc_t dw = dwaddr_from_waddr(bbs[bb_idx].entry_pcw);

                if (!bitvector_qry(dw_accessed, dw)) {
                    ++ncold_misses;
                    ninsns_from_cold_misses += bbs[bb_idx].next_pcw - bbs[bb_idx].entry_pcw;
                }

                bitvector_set(dw_accessed, dw);
            }

            // assume fully associative cache
            // - icache course limit : 256B (32 DWs)
            // - +4 DW victim cache gives 36 DW capacity at most
            const u64 cache_ndws[] = {1, 2, 4, 8, 16, 32, 36, 64};
            const f64 memory_throughput_dw_per_cycle = 1.0;
            printf("ndw_accesses: %llu, ndw_cold_misses: %llu, ninsns_from_cold_misses: %llu, \n", nbbs, ncold_misses, ninsns_from_cold_misses);
            printf("cache_ndw | nmisses (\" cold excluded) | max IPC (\" cold excluded)\n");
            for (u64 ndw_i = 0; ndw_i < carray_len(cache_ndws); ++ndw_i) {
                const u64 cache_ndw = cache_ndws[ndw_i];
                __Assert(cache_ndw <= 64);
                u64     cache_vld = 0;
                pc_t    cache_dw[cache_ndw];
                u64     cache_next[cache_ndw]; // @Consider: accelerate with SIMD search over array, or max heap (if care)

                u64 nmisses = 0;
                for (u64 i = 0; i < nbbs; ++i) {
                    const pc_t dw = dwaddr_from_waddr(bbs[i].entry_pcw);

                    b8 hit = 0;
                    u64 read_way;
                    // trust only if full (i.e. all valid):
                    u64 victim_way  = 0;
                    u64 victim_next = 0;
                    for (u64 way = 0; way < cache_ndw; ++way) {
                        const b8 way_vld = (cache_vld >> way) & 1;
                        if (way_vld && (cache_dw[way] == dw)) {
                            hit = 1;
                            read_way = way;
                        }

                        if (cache_next[way] > victim_next) {
                            victim_way  = way;
                            victim_next = cache_next[way];
                        }
                    }

                    if (!hit) {
                        const b8 full = cache_vld == mask_from_nbits(cache_ndw);
                        ++nmisses;
                        if (full) {
                            if (next[i] >= victim_next) {
                                // used later than everything in cache: read the block from main memory but do not store in cache
                                continue;
                            }
                            read_way = victim_way;
                        } else {
                            read_way = __builtin_ctzll((~cache_vld) & mask_from_nbits(cache_ndw));
                        }
                    }

                    cache_vld |= (1ull << read_way);
                    cache_dw[read_way] = dw;
                    cache_next[read_way] = next[i];

                }
                printf("%4llu %8llu (%8llu) %8.2f (%8.2f)\n",
                    cache_ndw,
                    nmisses,
                    nmisses - ncold_misses,
                    memory_throughput_dw_per_cycle*(f64)cpu.ninsns/(f64)nmisses,
                    memory_throughput_dw_per_cycle*((f64)(cpu.ninsns - ninsns_from_cold_misses))/((f64)(nmisses - ncold_misses))
                );

            }

            arena_rewind(snap);
        }

        sb_64B3S = (struct sub_block_shape) {
            .align_nbits    = 4, // log2(64B / (4B/word)) = 4
            .nbranch_slots  = 3
        };
        // struct basic_block_trace bb_trace       = write_bb_trace(persist, &branch_trace, NULL);
        sb_64B3S_trace = write_bb_trace(persist, &branch_trace, &sb_64B3S);

        // >> PHASE 2: replay traces
        // >>>> 2a): deterministic predictors

        // direction predictors: for now, assume perfect target prediction/BTB (with predecoded _b_info's)
        always_take_nflushes    = 0;
        always_ntake_nflushes   = 0;

        bimodal = (struct bimodal) {.pcw_nbits=10};
        {
            __Assert(bimodal.pcw_nbits <= PCW_NBITS);
            u64 nwins   = 1 << (max(bimodal.pcw_nbits, LOG2_NSCs_PER_U64)-LOG2_NSCs_PER_U64);
            bimodal.scs = arena_push_array(persist, bimodal.scs, nwins);
            for (u64 i = 0; i < nwins; ++i)
                bimodal.scs[i] = U64_SC_WIN_DEFAULT;
            bimodal.nflushes= 0;
        }

        gshare_classic= gshare_init(persist, 10, 10);
        gshare_fold   = gshare_init(persist, 10, 16);
        {
            __Assert(sb_64B3S.align_nbits   <= PCW_NBITS);
            __Assert(sb_64B3S.nbranch_slots > 0);
            __Assert(sb_64B3S.nbranch_slots <= (1 << sb_64B3S.align_nbits)); // a bb can only fill 1 << align_nbits branch slots
        }

        // target predictors: for now, assume perfect direction prediction
        btb = (struct btb) {.nsets=64, .nways=4};
        // struct btb btb = {.nsets=8, .nways=4};
        // struct btb btb = {.nsets=4, .nways=2};

        // struct btb btb = {.nsets=2, .nways=2};
        // struct btb btb = {.nsets=1, .nways=1};
        {
            const u64 nsets = btb.nsets;
            const u64 nways = btb.nways;

            __Assert(is_pow2(nsets));
            const u64 nset_bits = __builtin_ctzll(nsets);
            btb.nset_bits = nset_bits;
            __Assert(nset_bits <= PCW_NBITS);
            const u64 ntag_bits = PCW_NBITS - nset_bits;
            btb.ntag_bits = ntag_bits;
            // printf("garbage: %u\n", ;

            const u64 nels = nsets * nways;
            __Assert(nways > 0 && nways <= 64);
            btb.vlds= arena_push_array(persist, ((u64 *)NULL), nsets);
            btb.rus = arena_push_array(persist, ((u64 *)NULL), nsets);
            btb.tags= arena_push_array(persist, btb.tags, nels);
            btb.ages= arena_push_array(persist, btb.ages, nels);
            btb.tgts= arena_push_array(persist, btb.tgts, nels);

            btb.cur_age = 0;
            memset(btb.stats, 0, sizeof(btb.stats));
        }

        // global state
        u64 ghr = 0;
        for (u64 i = 0; i < branch_trace.nbranches; ++i) {
            const struct branch_info *b_info = &branch_trace.b_infos[i];
            const pc_t pcw  = b_info->pcw;
            const pc_t tgtw = b_info->targetw;

            // target predictors: for now, we assume perfect direction prediction
            {
                // take |  hit | tgt_match | classification
                //  1       1        1           take        (good)
                //  1       1        0           hit_wrong   (bad)
                //  1       0        -           miss        (bad)
                //  0       -        -           ntake_right (good)
                const pc_t set = pcw & mask_from_nbits(btb.nset_bits);
                const tag_t tag = (pcw >> btb.nset_bits) & mask_from_nbits(btb.ntag_bits);
                const u64 set_off = set * btb.nways;
                const u64 way_mask = mask_from_nbits(btb.nways);

                b8  hit = 0;
                u64 hit_way;
                b8  any_nvld = 0;
                u64 nvld_way;// consulted only when any_nvld
                u64 lru_way; // ""
                u64 nru_way; // ""
                {
                    const u64 set_vlds = btb.vlds[set];
                    const u64 set_nvlds = (~set_vlds) & way_mask;
                    any_nvld = !!set_nvlds;
                    nvld_way = __builtin_ctzll(set_nvlds);

                    u32 lru_age_so_far = UINT32_MAX;
                    for (u64 w = 0; w < btb.nways; ++w) {
                        const u64 flat_w = set_off + w;
                        const u64 way_age= btb.ages[flat_w];
                        if (way_age < lru_age_so_far) {
                            lru_age_so_far = way_age;
                            lru_way = w;
                        }

                        if (((set_vlds >> w) & 1) && (btb.tags[flat_w] == tag)) {
                            hit     = 1;
                            hit_way = w;
                        }
                    }

                    // with 1 way, its bit is always set after the first fill, so there is no 0 bit to find
                    nru_way = btb.nways == 1 ? 0 : __builtin_ctzll((~btb.rus[set]) & way_mask);
                }

                // assume perfect RAS (need hit in BTB to determine if branch is a return)
                const b8 match  = hit && (b_info->hint_ret || tgtw == btb.tgts[set_off + hit_way]);
                ++btb.stats[b_info->take<<2 | hit<<1 | match];

                if (!hit && b_info->take) // allocate only on take
                    // hit_way = any_nvld ? nvld_way : lru_way;
                    hit_way = any_nvld ? nvld_way : nru_way;
                
                if (hit || b_info->take) {
                    const u64 flat_hit_way = set_off + hit_way;
                    btb.vlds[set] |= 1ull << hit_way;
                    btb.rus[set] |= 1ull << hit_way;
                    if (btb.rus[set] == way_mask)
                        btb.rus[set] = 1ull << hit_way;

                    btb.tags[flat_hit_way] = tag;
                    __Assert(btb.cur_age < UINT32_MAX);
                        // @Todo: age counter breaks when it overflows (after around 4 billion accesses), so we must
                        // invalidate the cache (the ensuing compulsory misses will be a negligible proportion) but traces
                        // are too short to warrant this measure
                    btb.ages[flat_hit_way] = btb.cur_age++;
                    btb.tgts[flat_hit_way] = tgtw;
                }
            }

            if (b_info->cond) {
                always_take_nflushes  += !b_info->take;
                always_ntake_nflushes += b_info->take;

                { // bimodal
                    u64 idx = pcw & mask_from_nbits(bimodal.pcw_nbits);
                    u8 sc   = sc_get(bimodal.scs, idx);
                    bimodal.nflushes += scn_take(sc, 2) != b_info->take;

                    sc_update(bimodal.scs, idx, scn_next(sc, 2, b_info->take));
                }
            }
            gshare_update(&gshare_classic,  ghr, b_info);
            gshare_update(&gshare_fold,     ghr, b_info);

            // update global state
            update_ghr(&ghr, b_info->take);

        }

    }

    barrier_sync(&g.b, &local_sense);

    // >>>> 2b): non-deterministic predictors
    // #define NRNG_SEEDS 4
    #define NRNG_SEEDS 64
    static u64 tage_pure_nflushes               [NRNG_SEEDS];
    static u64 tage_sc_low_nflushes             [NRNG_SEEDS];
    static u64 tage_sc_medium_nflushes          [NRNG_SEEDS];
    static u64 tage_sc_high_nflushes            [NRNG_SEEDS];
    static u64 bb_tage_nflushes                 [NRNG_SEEDS];
    static u64 ahead_bb_tage_pure_nflushes      [NRNG_SEEDS];
    static u64 ahead_bb_tage_sc_low_nflushes    [NRNG_SEEDS];
    static u64 ahead_bb_tage_sc_medium_nflushes [NRNG_SEEDS];
    static u64 ahead_bb_tage_sc_high_nflushes   [NRNG_SEEDS];

    u64 rng_seeds[NRNG_SEEDS];
    for (u64 i = 0; i < NRNG_SEEDS; ++i)
        rng_seeds[i] = inthash_mix(i+1);

    u64 my_start;
    u64 my_nseeds;
    { // @Todo: package this as helper
        u64 base            = NRNG_SEEDS / g.nthreads;
        u64 leftover        = NRNG_SEEDS % g.nthreads;
        b8  has_extra       = thread_id < leftover;

        u64 extras_before   = has_extra ? thread_id : leftover;
        my_start            = base * thread_id + extras_before;
        my_nseeds           = base + has_extra;
    }

    if (my_nseeds > 0) {
        u64 my_tage_pure_nflushes              [my_nseeds];
        u64 my_tage_sc_low_nflushes            [my_nseeds];
        u64 my_tage_sc_medium_nflushes         [my_nseeds];
        u64 my_tage_sc_high_nflushes           [my_nseeds];
        u64 my_bb_tage_nflushes                [my_nseeds];
        u64 my_ahead_bb_tage_pure_nflushes     [my_nseeds];
        u64 my_ahead_bb_tage_sc_low_nflushes   [my_nseeds];
        u64 my_ahead_bb_tage_sc_medium_nflushes[my_nseeds];
        u64 my_ahead_bb_tage_sc_high_nflushes  [my_nseeds];

        for (u64 i = 0; i < my_nseeds; ++i) {
            const u64 rng_seed = rng_seeds[my_start + i];

            struct arena_mark snap = arena_snap(persist);

            struct tage tage_pure       = {0};
            struct tage tage_sc_low     = {0};
            struct tage tage_sc_medium  = {0};
            struct tage tage_sc_high    = {0};
            struct bb_tage bb_tage  = {0};
            struct ahead_bb_tage ahead_bb_tage_pure     = {0};
            struct ahead_bb_tage ahead_bb_tage_sc_low   = {0};
            struct ahead_bb_tage ahead_bb_tage_sc_medium= {0};
            struct ahead_bb_tage ahead_bb_tage_sc_high  = {0};

            // u64 tc_Ls[] = {2, 4, 8, 16};
            // u64 tc_Ls[] = {4, 8, 16, 32};
            u64 tc_Ls[] = {2, 4, 8, 16, 32, 64};
            // @Todo: find a single-branch that beats ahead_bb_tage. It should be possible.
            struct _tage_config cfg = {
                .rng_seed   = rng_seed,
                // .rng_seed   = XORSHIFT64_INITIAL,

                .idx_nbits  = 10,
                .path_nbits = 16,
                .tc_Ls_array= array_from_carray(tc_Ls)
            };
            cfg.sc_setting  = SC_NONE;  tage_pure       = tage_init(persist, &cfg);
            cfg.sc_setting  = SC_LOW;   tage_sc_low     = tage_init(persist, &cfg);
            cfg.sc_setting  = SC_MEDIUM;tage_sc_medium  = tage_init(persist, &cfg);
            cfg.sc_setting  = SC_HIGH;  tage_sc_high    = tage_init(persist, &cfg);

            bb_tage = bb_tage_init(persist, &cfg);
            struct _ahead_bb_tage_config ahead_cfg = {
                .tage_cfg           = cfg,
                .sb_shape           = sb_64B3S,
                // .base_ahead_ncycles = 2,
                .base_ahead_ncycles = 0,
                .tc_ahead_ncycles   = 2,
                .sc_ahead_ncycles   = 2
            };
            ahead_cfg.tage_cfg.sc_setting = SC_NONE;    ahead_bb_tage_pure      = ahead_bb_tage_init(persist, &ahead_cfg);
            ahead_cfg.tage_cfg.sc_setting = SC_LOW;     ahead_bb_tage_sc_low    = ahead_bb_tage_init(persist, &ahead_cfg);
            ahead_cfg.tage_cfg.sc_setting = SC_MEDIUM;  ahead_bb_tage_sc_medium = ahead_bb_tage_init(persist, &ahead_cfg);
            ahead_cfg.tage_cfg.sc_setting = SC_HIGH;    ahead_bb_tage_sc_high   = ahead_bb_tage_init(persist, &ahead_cfg);

            for (u64 i = 0; i < branch_trace.nbranches; ++i) {
                const struct branch_info *b_info = &branch_trace.b_infos[i];

                tage_update(&tage_pure, b_info);
                tage_update(&tage_sc_low, b_info);
                tage_update(&tage_sc_medium, b_info);
                tage_update(&tage_sc_high, b_info);
            }

            for (u64 i = 0; i < sb_64B3S_trace.nbbs; ++i) {
                const struct basic_block *sub_bb = &sb_64B3S_trace.bbs[i];

                bb_tage_update(&bb_tage, sub_bb, &sb_64B3S);
                ahead_bb_tage_update(&ahead_bb_tage_pure,       &sb_64B3S_trace, i);
                ahead_bb_tage_update(&ahead_bb_tage_sc_low,     &sb_64B3S_trace, i);
                ahead_bb_tage_update(&ahead_bb_tage_sc_medium,  &sb_64B3S_trace, i);
                ahead_bb_tage_update(&ahead_bb_tage_sc_high,    &sb_64B3S_trace, i);
            }

            my_tage_pure_nflushes               [i] = tage_pure.nflushes;
            my_tage_sc_low_nflushes             [i] = tage_sc_low.nflushes;
            my_tage_sc_medium_nflushes          [i] = tage_sc_medium.nflushes;
            my_tage_sc_high_nflushes            [i] = tage_sc_high.nflushes;
            my_bb_tage_nflushes                 [i] = bb_tage.nflushes;
            my_ahead_bb_tage_pure_nflushes      [i] = ahead_bb_tage_pure.nflushes;
            my_ahead_bb_tage_sc_low_nflushes    [i] = ahead_bb_tage_sc_low.nflushes;
            my_ahead_bb_tage_sc_medium_nflushes [i] = ahead_bb_tage_sc_medium.nflushes;
            my_ahead_bb_tage_sc_high_nflushes   [i] = ahead_bb_tage_sc_high.nflushes;

            arena_rewind(snap);
        }

        for (u64 i = 0; i < my_nseeds; ++i) {
            tage_pure_nflushes              [my_start+i] = my_tage_pure_nflushes              [i];
            tage_sc_low_nflushes            [my_start+i] = my_tage_sc_low_nflushes            [i];
            tage_sc_medium_nflushes         [my_start+i] = my_tage_sc_medium_nflushes         [i];
            tage_sc_high_nflushes           [my_start+i] = my_tage_sc_high_nflushes           [i];
            bb_tage_nflushes                [my_start+i] = my_bb_tage_nflushes                [i];
            ahead_bb_tage_pure_nflushes     [my_start+i] = my_ahead_bb_tage_pure_nflushes     [i];
            ahead_bb_tage_sc_low_nflushes   [my_start+i] = my_ahead_bb_tage_sc_low_nflushes   [i];
            ahead_bb_tage_sc_medium_nflushes[my_start+i] = my_ahead_bb_tage_sc_medium_nflushes[i];
            ahead_bb_tage_sc_high_nflushes  [my_start+i] = my_ahead_bb_tage_sc_high_nflushes  [i];

        }
    }

    barrier_sync(&g.b, &local_sense);

    if (thread_id == 0) {
        u64 ncond       = 0;
        u64 njalr       = 0;
        u64 nhint_ret   = 0;
        u64 nhint_call  = 0;
        u64 ncold_target_misses = 0;
        for (u64 w = 0; w < BIN_NWORDS; ++w) {
            const struct trace_info *t_info = &t_infos[w];
            if (t_info->is_branch) {
                ncold_target_misses += t_info->branch.ntakes != 0;
                    // in a perfect target predictor, a taken branch
                    // 1. misses unavoidably on the first encounter
                    // 2. hits on each subsequent encounter

                const u64 nexecs = t_info->nexecs;

                if (t_info->branch.cond)        ncond       += nexecs;
                if (t_info->branch.jalr)        njalr       += nexecs;
                if (t_info->branch.hint_ret)    nhint_ret   += nexecs;
                if (t_info->branch.hint_call)   nhint_call  += nexecs;

                // if (t_info->branch.taken_targetw_ever_changed)
                //     printf("0x%8x\n", w << 2);j

            }
        }

        // if (branch_trace.nbranches < 1000)
        //     return 0;
        printf("ninsns:     %8llu\n", cpu.ninsns);
        printf("  branches: %8llu\n", branch_trace.nbranches);
        printf("    cond:   %8llu\n", ncond);
        printf("    uncond: %8llu\n", branch_trace.nbranches-ncond);
        printf("      jalr: %8llu\n", njalr);
        printf("      ret:  %8llu\n", nhint_ret);
        printf("      call: %8llu\n", nhint_call);
        printf("\n");
        const u64 btb_nbad  = btb.stats[0b110] + btb.stats[0b100] + btb.stats[0b101];
        const u64 btb_ngood = branch_trace.nbranches - btb_nbad;
        const u64 btb_ntake = btb.stats[0b100] + btb.stats[0b110] + btb.stats[0b111]; // number taken, not not-taken
        printf("btb:take_acc:      %.2lf%%\n", 100.0 * (f64)btb.stats[0b111] / (f64)btb_ntake);
        printf("    good_rate:     %.2lf%%\n", 100.0 * ((f64)btb_ngood / (f64)branch_trace.nbranches));
        printf("    warm_take_acc: %.2lf%% (%llu cold misses excluded)\n", 100.0 * (f64)btb.stats[0b111] / ((f64)btb_ntake - ncold_target_misses), ncold_target_misses);
        printf("    warm_good_rate:%.2lf%% \"\n", 100.0 * ((f64)btb_ngood / ((f64)branch_trace.nbranches - ncold_target_misses)));
        printf("\n");

        #define print_stats(name, x) printf("%-32s %5llu\n", #name ":", (u64)(x))
        print_stats(always_take,    always_take_nflushes);
        print_stats(always_ntake,   always_ntake_nflushes);
        print_stats(bimodal,        bimodal.nflushes);
        print_stats(gshare_classic, gshare_classic.nflushes);
        print_stats(gshare_fold,    gshare_fold.nflushes);
        #undef print_stats

        #define print_stats(name, n)    \
        do {                            \
            const struct stats s_ = stats_from_u64s(name##_nflushes, (n));  \
            printf("%-32s %7.1f ± %.1f (sem, n=%llu)\n", #name ":", s_.mean, s_.sem, (u64)(n)); \
        } while (0)
        print_stats(tage_pure,      NRNG_SEEDS);
        print_stats(tage_sc_low,    NRNG_SEEDS);
        print_stats(tage_sc_medium, NRNG_SEEDS);
        print_stats(tage_sc_high,   NRNG_SEEDS);
        print_stats(bb_tage,        NRNG_SEEDS);
        print_stats(ahead_bb_tage_pure,     NRNG_SEEDS);
        print_stats(ahead_bb_tage_sc_low,   NRNG_SEEDS);
        print_stats(ahead_bb_tage_sc_medium,NRNG_SEEDS);
        print_stats(ahead_bb_tage_sc_high,  NRNG_SEEDS);
        #undef print_stats
        printf("sup_miao: %lf\n", (f64)persist->cmt / (f64)MB);

        // printf("\n");
        // printf("always_take:    %.2lf%%\n",     100.0*(f64)always_take_nflushes     / (f64)ncond);
        // printf("always_ntake:   %.2lf%%\n",     100.0*(f64)always_ntake_nflushes    / (f64)ncond);
        // printf("bimodal:        %.2lf%%\n",     100.0*(f64)bimodal.nflushes         / (f64)ncond);
        // printf("gshare_classic: %.2lf%%\n",     100.0*(f64)gshare_classic.nflushes  / (f64)ncond);
        // printf("gshare_fold:    %.2lf%%\n",     100.0*(f64)gshare_fold.nflushes     / (f64)ncond);
        // printf("tage_pure:      %.2lf%%\n",     100.0*(f64)tage_pure.nflushes       / (f64)ncond);
        // printf("tage_sc_low:    %.2lf%%\n",     100.0*(f64)tage_sc_low.nflushes     / (f64)ncond);
        // printf("tage_sc_medium: %.2lf%%\n",     100.0*(f64)tage_sc_medium.nflushes  / (f64)ncond);
        // printf("tage_sc_high:   %.2lf%%\n",     100.0*(f64)tage_sc_high.nflushes    / (f64)ncond);
        // printf("bb_tage:        %.2lf%%\n",     100.0*(f64)bb_tage.nflushes         / (f64)ncond);
        // printf("ahead_bb_tage:  %.2lf%%\n",     100.0*(f64)ahead_bb_tage.nflushes   / (f64)ncond);
    }

    return NULL;
}

#include <pthread.h>
int main(int argc, char **argv)
{
    const u64 nthreads = 8;
    // const u64 nthreads = 1;
    pthread_t threads[nthreads];
    g = (struct shared_context) {
        .argc       = argc,
        .argv       = argv,
        .nthreads   = nthreads,
        .b          = barrier_init(nthreads)
    };

    for (u64 i = 0; i < g.nthreads; ++i) {
        int rc = pthread_create(&threads[i], NULL, thread_main, (void *)i);
        __Assert(rc == 0);
    }

    for (u64 i = 0; i < nthreads; ++i)
        pthread_join(threads[i], NULL);

    return 0;
}