// TAGE-SC from A. Seznec, "TAGE: an engineering cookbook", Inria RR-9561, November 2024.
// C port of the simulator released with the report,
//   https://files.inria.fr/pacap/seznec/TageCookBook/predictor.h
// in its default configuration:
//   AHEAD=0 (1-block ahead), MAXBR=4 branches per block, NHIST=14 logical tagged tables on 7 physical tables
//   (ADJACENTTABLE, SHARED), 2-way partially skewed associativity (PSK, REPSK), OPTGEOHIST,
//   FILTERALLOCATION, FORCEU, PROTECTRECENTALLOCUSEFUL, UPDATEALTONWEAKMISP,
//   SC = SCMEDIUM + SCFULL (PC/TAGE-output tables + BrIMLI, TaIMLI, forward-path, backward-path tables),
//   FORCEONHIGHCONF.
// The INTERLEAVED, AHEAD=2, RANDINIT/WARM and non-SC paths of the original are not ported.
// State variables keep the original names so this can be read side by side with predictor.h.
//
// Requires from ds.h: u8..u64, i8..i64, b8, struct arena, arena_push_array, __Assert.
// Uses pow() from <math.h> (link with -lm on Linux).
//
// PCs and targets are passed as word addresses (pc >> 2): the original adds 1 to a branch PC to get
// its fall-through, which is exact for word addresses. With word addresses the IMLI region
// ((pc & 65535) >> 6) is 64 instructions (256 bytes).

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TSC_NHIST               14      // logical tagged tables
#define TSC_NNHIST              18      // length of the geometric series the 14 lengths are picked from
#define TSC_MAXBR               4       // branches per instruction block (power of 2)
#define TSC_NBREADPERTABLE      4       // predictions read per table for a block
#define TSC_UWIDTH              2
#define TSC_LOGASSOC            1
#define TSC_ASSOC               (1 << TSC_LOGASSOC)
#define TSC_TBITS               12
#define TSC_HYSTSHIFT           1       // bimodal hysteresis shared by 2 entries
#define TSC_BIMWIDTH            3
#define TSC_CWIDTH              3
#define TSC_PERCWIDTH           6       // SC counter width
#define TSC_WIDTHRES            8       // SC threshold width
#define TSC_PHISTWIDTH          27
#define TSC_HISTBUFFERLENGTH    4096
#define TSC_BORNTICK            4096

#define tsc_mask(n)             ((1ull << (n)) - 1)

struct tsc_gentry { i8 ctr; u16 tag; i8 u; };   // tagged entry
struct tsc_bentry { i8 hyst; i8 pred; };        // bimodal entry: hyst of entry k lives in entry k >> HYSTSHIFT

// cyclic shift register folding OLENGTH history bits into CLENGTH bits
struct tsc_fold { u32 comp; i32 CLENGTH, OLENGTH, OUTPOINT; };

struct tage_sc {
    // parameters, derived from logscale (3 ~ 545 Kbits, 0 ~ 70 Kbits)
    i32 LOGG, LOGB, LOGBIAS;
    i32 m[TSC_NHIST + 1];                       // history lengths, in history bits (4 per block)

    // TAGE
    struct tsc_bentry *btable;
    struct tsc_gentry *gtable[TSC_NHIST + 1];   // T9..T14 alias the physical tables of T1..T6
    struct tsc_fold    ch_i[TSC_NHIST + 1];
    struct tsc_fold    ch_t[2][TSC_NHIST + 1];
    u8  ghist[TSC_HISTBUFFERLENGTH];
    u32 ptghist;
    u64 phist;                                  // path history, 27 bits
    u32 GH;                                     // another form of path history
    u64 Numero;                                 // number of the branch in the current block
    u64 PCBLOCK;
    i32 TICK, TICKH;
    i8  CountMiss11, CountLowConf;
    i8  COUNT50[TSC_NHIST + 1], COUNT16_31[TSC_NHIST + 1];
    u32 Seed;

    // SC
    i8 *BiasPC, *BiasPCLMAP, *IBIAS, *IIBIAS, *BBIAS, *FBIAS;
    i8  BiasLMAP[4];
    i32 updatethreshold;
    u64 TaIMLI, BrIMLI, F_TaIMLI, F_BrIMLI, BHIST, FHIST;
    u64 PrevF_TaIMLI, PrevF_BrIMLI, PrevBHIST, PrevFHIST;
    u64 LastBack, LastBackPC, BBHIST;

    // per-prediction state, consumed by the update
    u32 AHGI[TSC_NHIST + 1], AHGTAG[TSC_NHIST + 1];
    u32 GI[TSC_NHIST + 1], GTAG[TSC_NHIST + 1], GGI[TSC_ASSOC][TSC_NHIST + 1];
    i32 BI;
    i8  BIM;
    i32 HitBank, AltBank, HCpredBank, HitAssoc, AltAssoc, HCpredAssoc;
    b8  LongestMatchPred, HCpred, alttaken, tage_pred, predTSC, predSC;
    i32 TAGECONF;
    i32 SUMSC;

    u64 nflushes;
};

#define tsc_entry(t, i, j)  (&(t)->gtable[i][(t)->GGI[j][i] + (j)])
#define tsc_weak(ctr)       (abs(2 * (ctr) + 1) == 1)

static inline void tsc_fold_init(struct tsc_fold *f, i32 original_length, i32 compressed_length)
{
    f->comp     = 0;
    f->OLENGTH  = original_length;
    f->CLENGTH  = compressed_length;
    f->OUTPOINT = original_length % compressed_length;
}

static inline void tsc_fold_update(struct tsc_fold *f, const u8 *h, u32 PT)
{
    f->comp  = (f->comp << 1) ^ h[PT & (TSC_HISTBUFFERLENGTH - 1)];
    f->comp ^= (u32)h[(PT + (u32)f->OLENGTH) & (TSC_HISTBUFFERLENGTH - 1)] << f->OUTPOINT;
    f->comp ^= f->comp >> f->CLENGTH;
    f->comp &= tsc_mask(f->CLENGTH);
}

static inline void tsc_ctrupdate(i8 *ctr, b8 taken, i32 nbits)
{
    if (taken) {
        if (*ctr < (1 << (nbits - 1)) - 1)
            ++*ctr;
    } else {
        if (*ctr > -(1 << (nbits - 1)))
            --*ctr;
    }
}

static inline i32 tsc_incval(i8 ctr) { return 2 * ctr + 1; }

// MYRANDOM, with the original's int wraparound made explicit
static inline u32 tsc_random(struct tage_sc *t)
{
    u32 s = t->Seed + 1;
    s += (u32)t->phist;
    s  = (u32)((i32)s >> 21) + (s << 11);
    s += t->ptghist;
    s  = (u32)((i32)s >> 10) + (s << 22);
    s += t->GTAG[4];
    t->Seed = s;
    return s;
}

// path-history mixing function F
static inline u32 tsc_F(const struct tage_sc *t, u64 A, i32 size, i32 bank)
{
    const i32 LOGG = t->LOGG;
    A &= tsc_mask(size);
    u64 A1 = A & tsc_mask(LOGG);
    u64 A2 = A >> LOGG;
    if (bank < LOGG)
        A2 = ((A2 << bank) & tsc_mask(LOGG)) ^ (A2 >> (LOGG - bank));
    A = A1 ^ A2;
    if (bank < LOGG)
        A = ((A << bank) & tsc_mask(LOGG)) ^ (A >> (LOGG - bank));
    return (u32)A;
}

static inline u32 tsc_gindex(const struct tage_sc *t, u32 PC, i32 bank)
{
    i32 logg    = t->LOGG + (bank <= 1);   // SHARED: T1 indexes its double-size physical table with one more bit
    i32 M       = t->m[bank] > TSC_PHISTWIDTH ? TSC_PHISTWIDTH : t->m[bank];
    u32 index   = PC ^ (PC >> (abs(logg - bank) + 1)) ^ t->ch_i[bank].comp ^ tsc_F(t, t->phist, M, bank);
    return (index ^ (index >> logg) ^ (index >> 2 * logg)) & tsc_mask(logg);
}

// signed (arithmetic) shifts as in the original
static inline u32 tsc_gtag(const struct tage_sc *t, u32 PC, i32 bank)
{
    i32 tag = (i32)(PC ^ (PC >> 2));
    i32 M   = t->m[bank] > TSC_PHISTWIDTH ? TSC_PHISTWIDTH : t->m[bank];
    tag  = (tag >> 1) ^ (i32)((u32)(tag & 1) << 10) ^ (i32)tsc_F(t, t->phist, M, bank);
    tag ^= (i32)(t->ch_t[0][bank].comp ^ (t->ch_t[1][bank].comp << 1));
    tag ^= tag >> TSC_TBITS;
    tag ^= tag >> (TSC_TBITS - 2);
    return (u32)tag & tsc_mask(TSC_TBITS);
}

static inline b8 tsc_getbim(struct tage_sc *t)
{
    i8 hyst     = t->btable[t->BI >> TSC_HYSTSHIFT].hyst;
    t->BIM      = t->btable[t->BI].pred ? hyst : -1 - hyst;
    t->TAGECONF = 3 * (hyst != 0);
    return t->btable[t->BI].pred != 0;
}

static inline void tsc_baseupdate(struct tage_sc *t, b8 taken)
{
    i8 inter = t->BIM;
    tsc_ctrupdate(&inter, taken, TSC_BIMWIDTH);
    t->btable[t->BI].pred                    = inter >= 0;
    t->btable[t->BI >> TSC_HYSTSHIFT].hyst  = inter >= 0 ? inter : -inter - 1;
}

// SC table indices: only the block address, the branch number, LongestMatchPred/HCpred and global histories
static inline u32 tsc_psnum(const struct tage_sc *t) { return (u32)(t->Numero & (TSC_MAXBR - 1)) << 2; }
static inline u32 tsc_ind_lmap(const struct tage_sc *t) { return t->LongestMatchPred + (t->HCpred << 1); }

static inline u32 tsc_ind_pc(const struct tage_sc *t)
{
    u64 p = t->PCBLOCK;
    return (u32)((p ^ (p >> (t->LOGBIAS - 5))) & tsc_mask(t->LOGBIAS)) ^ tsc_psnum(t);
}

static inline u32 tsc_ind_pclmap(const struct tage_sc *t)
{
    return tsc_ind_pc(t) ^ ((u32)(t->LongestMatchPred ^ (t->HCpred << 1)) << (t->LOGBIAS - 2));
}

static inline u32 tsc_ind_bhist(const struct tage_sc *t)
{
    u64 p = t->PCBLOCK;
    return (u32)((p ^ t->PrevBHIST ^ (p >> (t->LOGBIAS - 4))) & tsc_mask(t->LOGBIAS)) ^ tsc_psnum(t);
}

static inline u32 tsc_ind_fhist(const struct tage_sc *t)
{
    u64 p = t->PCBLOCK;
    return (u32)((p ^ t->PrevFHIST ^ (p >> (t->LOGBIAS - 3))) & tsc_mask(t->LOGBIAS)) ^ tsc_psnum(t);
}

static inline u32 tsc_ind_imlibr(const struct tage_sc *t)
{
    u64 p = t->PCBLOCK;
    return (u32)((p ^ t->PrevF_BrIMLI ^ (p >> (t->LOGBIAS - 6))) & tsc_mask(t->LOGBIAS)) ^ tsc_psnum(t);
}

static inline u32 tsc_ind_imlita(const struct tage_sc *t)
{
    u64 p = t->PCBLOCK;
    return (u32)(((p >> 4) ^ t->PrevF_TaIMLI ^ (p << (t->LOGBIAS - 4))) & tsc_mask(t->LOGBIAS)) ^ tsc_psnum(t);
}

struct tage_sc tage_sc_init(struct arena *a, i32 logscale)
{
    __Assert(logscale >= 0 && logscale <= 4);

    struct tage_sc t = {0};
    t.LOGG      = 8 + logscale - TSC_LOGASSOC;     // way size of a logical table (LOGT - LOGASSOC)
    t.LOGB      = 11 + logscale;
    t.LOGBIAS   = 7 + logscale;
    const i32 minhist = logscale == 0 ? 1 : 2;
    const i32 maxhist = logscale == 4 ? 350 : 250;

    // OPTGEOHIST: pick 14 lengths from an 18-element geometric series, concentrated in the middle
    i32 mm[TSC_NNHIST + 1];
    mm[1] = minhist;
    for (i32 i = 2; i <= TSC_NNHIST; ++i)
        mm[i] = (i32)((double)minhist * pow((double)maxhist / (double)minhist,
                                            (double)(i - 1) / (double)(TSC_NNHIST - 1)) + 0.5);
    for (i32 i = 2; i <= TSC_NNHIST; ++i)
        if (mm[i] <= mm[i - 1] + 1)
            mm[i] = mm[i - 1] + 1;
    i32 PT = 1;
    for (i32 i = 1; i <= 3; i += 2)         t.m[PT++] = mm[i];
    for (i32 i = 5; i <= 14; ++i)           t.m[PT++] = mm[i];
    PT = TSC_NHIST;
    for (i32 i = TSC_NNHIST; i > 14; i -= 2) t.m[PT--] = mm[i];
    for (i32 i = 1; i <= TSC_NHIST; ++i)
        t.m[i] <<= 2;                       // 4 history bits per block
    __Assert(t.m[TSC_NHIST] < TSC_HISTBUFFERLENGTH);

    // SHARED: physical tables 1..6 are double size and also hold T9..T14
    for (i32 i = 1; i <= 8; ++i) {
        u64 n = (u64)TSC_ASSOC << (t.LOGG + (i <= 6));
        t.gtable[i] = arena_push_array(a, t.gtable[i], n);
        memset(t.gtable[i], 0, n * sizeof(*t.gtable[i]));
    }
    for (i32 i = 9; i <= TSC_NHIST; ++i)
        t.gtable[i] = t.gtable[i - 8];

    u64 nb   = 1ull << t.LOGB;
    t.btable = arena_push_array(a, t.btable, nb);
    for (u64 k = 0; k < nb; ++k)
        t.btable[k] = (struct tsc_bentry){.hyst = 1, .pred = 0};

    for (i32 i = 1; i <= TSC_NHIST; ++i) {
        tsc_fold_init(&t.ch_i[i],    t.m[i], 25 + (2 * ((i - 1) / 2) % 4));
        tsc_fold_init(&t.ch_t[0][i], t.m[i], 13);
        tsc_fold_init(&t.ch_t[1][i], t.m[i], 11);
    }

    u64 ns = 1ull << t.LOGBIAS;
    i8 **sc_tables[] = {&t.BiasPC, &t.BiasPCLMAP, &t.IBIAS, &t.IIBIAS, &t.BBIAS, &t.FBIAS};
    for (u64 k = 0; k < sizeof(sc_tables) / sizeof(*sc_tables); ++k) {
        *sc_tables[k] = arena_push_array(a, *sc_tables[k], ns);
        memset(*sc_tables[k], 0, ns);
    }
    for (u64 j = 0; j + 1 < ns; ++j) {      // as in the original, the last entry is left at 0
        if (!(j & 1)) {
            t.BBIAS[j]  = -1;
            t.FBIAS[j]  = -1;
            t.IBIAS[j]  = -1;
            t.IIBIAS[j] = -1;
        }
    }
    static const i8 pclmap_init[4] = {-8, 7, -32, 31};
    for (u64 j = 0; j < ns; ++j)
        t.BiasPCLMAP[j] = pclmap_init[j & 3];

    t.updatethreshold   = 23;
    t.CountMiss11       = -64;
    return t;
}

// storage budget in bits, as counted by the original's predictorsize()
u64 tage_sc_storage_bits(const struct tage_sc *t)
{
    u64 tage = (u64)TSC_NHIST * (1ull << t->LOGG) * (TSC_CWIDTH + TSC_UWIDTH + TSC_TBITS) * TSC_ASSOC
             + (1ull << t->LOGB) + (TSC_BIMWIDTH - 1) * (1ull << (t->LOGB - TSC_HYSTSHIFT))
             + t->m[TSC_NHIST] + TSC_PHISTWIDTH + 12 + 12 + 2 * 7 * (TSC_NHIST / 4) + 8 + 36;
    u64 sc   = TSC_WIDTHRES + TSC_PERCWIDTH * 2 * (1ull << t->LOGBIAS) + TSC_PERCWIDTH * 2
             + 3 * ((1ull << t->LOGBIAS) * TSC_PERCWIDTH + t->LOGBIAS) + 10      // SCFULL: FHIST, BHIST, TaIMLI
             +     ((1ull << t->LOGBIAS) * TSC_PERCWIDTH + t->LOGBIAS) + 10;     // SCMEDIUM: BrIMLI
    return tage + sc;
}

static void tsc_tagepred(struct tage_sc *t, u32 PC)
{
    t->HitBank = t->AltBank = t->HCpredBank = 0;

    // indices and tags depend only on the block; they are computed for its first branch
    if (t->Numero == 0) {
        for (i32 i = 1; i <= TSC_NHIST; ++i) {
            t->AHGI[i]   = tsc_gindex(t, PC, i);
            t->AHGTAG[i] = tsc_gtag(t, PC, i);
        }
        // SHARED: T(i) and T(i+8) use opposite halves of a physical table, selected by one bit of T1's index
        u32 X = t->AHGI[1] & 1;
        for (i32 i = 2; i <= 6; ++i)            t->AHGI[i] = (t->AHGI[i] << 1) ^ X;
        for (i32 i = 9; i <= TSC_NHIST; ++i)    t->AHGI[i] = (t->AHGI[i] << 1) ^ X ^ 1;
    }

    t->BI = (i32)((t->PCBLOCK ^ ((t->Numero & (TSC_NBREADPERTABLE - 1)) << (t->LOGB - 2))) & tsc_mask(t->LOGB));
    for (i32 i = 1; i <= TSC_NHIST; ++i) {
        t->GI[i]    = (t->AHGI[i] ^ (u32)((t->Numero & (TSC_NBREADPERTABLE - 1)) << (t->LOGG - TSC_LOGASSOC - 2))) * TSC_ASSOC;
        t->GTAG[i]  = t->AHGTAG[i] ^ (u32)t->Numero;
    }
    // ADJACENTTABLE: T(2i-1) and T(2i) are one physical table, read with T(2i-1)'s index
    for (i32 i = 2; i <= TSC_NHIST; i += 2)
        t->GI[i] = t->GI[i - 1];
    // PSK: way j > 0 XORs two tag bits into its index
    for (i32 i = 1; i <= TSC_NHIST; ++i) {
        for (i32 j = 0; j < TSC_ASSOC; ++j)
            t->GGI[j][i] = t->GI[i];
        for (i32 j = 1; j < TSC_ASSOC; ++j)
            t->GGI[j][i] ^= ((t->GTAG[i] >> (3 + 2 * j)) & 3) << (t->LOGG - 3);
    }

    t->alttaken         = tsc_getbim(t);
    t->HCpred           = t->alttaken;
    t->tage_pred        = t->alttaken;
    t->LongestMatchPred = t->alttaken;

    // longest matching table
    for (i32 i = TSC_NHIST; i > 0 && !t->HitBank; --i) {
        for (i32 j = 0; j < TSC_ASSOC; ++j) {
            struct tsc_gentry *e = tsc_entry(t, i, j);
            if (e->tag == t->GTAG[i]) {
                t->HitBank          = i;
                t->HitAssoc         = j;
                t->LongestMatchPred = e->ctr >= 0;
                t->TAGECONF         = abs(2 * e->ctr + 1) >> 1;
                break;
            }
        }
    }
    // second longest matching table: only needed at update
    for (i32 i = t->HitBank - 1; i > 0 && !t->AltBank; --i) {
        for (i32 j = 0; j < TSC_ASSOC; ++j) {
            if (tsc_entry(t, i, j)->tag == t->GTAG[i]) {
                t->AltAssoc = j;
                t->AltBank  = i;
                break;
            }
        }
    }
    // HCpred: longest matching entry whose counter is not weak
    if (t->HitBank > 0) {
        if (tsc_weak(tsc_entry(t, t->HitBank, t->HitAssoc)->ctr)) {
            for (i32 i = t->HitBank - 1; i > 0 && !t->HCpredBank; --i) {
                for (i32 j = 0; j < TSC_ASSOC; ++j) {
                    struct tsc_gentry *e = tsc_entry(t, i, j);
                    if (e->tag == t->GTAG[i] && !tsc_weak(e->ctr)) {
                        t->HCpredBank   = i;
                        t->HCpredAssoc  = j;
                        t->HCpred       = e->ctr >= 0;
                        break;
                    }
                }
            }
        } else {
            t->HCpredBank   = t->HitBank;
            t->HCpredAssoc  = t->HitAssoc;
            t->HCpred       = t->LongestMatchPred;
        }

        if (t->AltBank > 0)
            t->alttaken = tsc_entry(t, t->AltBank, t->AltAssoc)->ctr >= 0;
        t->tage_pred = t->LongestMatchPred;
    }
}

static b8 tsc_predict(struct tage_sc *t)
{
    tsc_tagepred(t, (u32)(t->PCBLOCK ^ (t->Numero << 5)));
    t->predSC = t->predTSC = t->tage_pred;

    // the four SC sums (one per LongestMatchPred/HCpred value) can be computed in parallel with TAGE
    i32 sum = 0;
    sum += tsc_incval(t->BiasLMAP[tsc_ind_lmap(t)]);
    sum += 2 * tsc_incval(t->BiasPC[tsc_ind_pc(t)]);
    sum += tsc_incval(t->BiasPCLMAP[tsc_ind_pclmap(t)]);
    t->predTSC = sum >= 0;              // when this is correct, TAGE does not allocate

    i32 full = tsc_incval(t->IIBIAS[tsc_ind_imlibr(t)])
             + tsc_incval(t->FBIAS[tsc_ind_fhist(t)])
             + tsc_incval(t->BBIAS[tsc_ind_bhist(t)])
             + tsc_incval(t->IBIAS[tsc_ind_imlita(t)]);
    sum += 2 * full;
    t->SUMSC = sum;

    b8 scpred = sum >= 0;
    t->predSC = scpred;
    // FORCEONHIGHCONF: a saturated TAGE counter wins against a low-confidence SC sum
    return (t->TAGECONF != 3 || abs(sum) >= t->updatethreshold / 2) ? scpred : t->LongestMatchPred;
}

// brtype: bit 1 = indirect jump or return (JALR), bit 0 = conditional
static void tsc_history_update(struct tage_sc *t, u64 PCBRANCH, u64 branchTarget, u8 brtype, b8 taken)
{
    if (t->Numero == TSC_MAXBR - 1 || taken) {          // end of the instruction block
        t->GH = (t->GH << 2) ^ (u32)PCBRANCH;
        u64 PC = t->PCBLOCK ^ (t->Numero << 5);
        t->GH <<= 2;
        u64 Successor = taken ? branchTarget ^ (branchTarget >> 4) : (PCBRANCH + 1) ^ ((PCBRANCH + 1) >> 4);
        t->GH ^= (u32)(t->Numero ^ Successor);

        // forward path, backward path and the two reengineered IMLI counters
        t->PrevF_TaIMLI = t->F_TaIMLI;
        t->PrevF_BrIMLI = t->F_BrIMLI;
        t->PrevBHIST    = t->BHIST;
        t->PrevFHIST    = t->FHIST;
        if (taken && branchTarget > PCBRANCH)
            t->FHIST = (t->FHIST << 3) ^ (branchTarget >> 2) ^ (PCBRANCH >> 1);
        if ((brtype & 2) == 0 && taken && branchTarget < PCBRANCH) {
            if (((branchTarget & 65535) >> 6) == t->LastBack) {        // TaIMLI: backward targets in the same region
                if (t->TaIMLI < tsc_mask(t->LOGBIAS))
                    ++t->TaIMLI;
            } else {
                t->BBHIST = (t->BBHIST << 1) ^ t->LastBack;
                t->TaIMLI = 0;
            }
            if (((PCBRANCH & 65535) >> 6) == t->LastBackPC) {          // BrIMLI: backward branches in the same region
                if (t->BrIMLI < tsc_mask(t->LOGBIAS))
                    ++t->BrIMLI;
            } else {
                t->BBHIST = (t->BBHIST << 1) ^ t->LastBackPC;
                t->BrIMLI = 0;
            }
            t->LastBack   = (branchTarget & 65535) >> 6;
            t->LastBackPC = (PCBRANCH & 65535) >> 6;
        }

        // 4 history bits per block, hashed from the block, the exit branch number and the target
        t->Numero = (t->Numero << 1) + taken;
        u32 T    = (u32)((PC ^ (PC >> 2)) ^ t->Numero ^ (branchTarget >> 3));
        u32 PATH = (u32)(PC ^ (PC >> 2) ^ (PC >> 4) ^ branchTarget ^ (t->Numero << 3));
        t->phist = ((t->phist << 4) ^ PATH) & tsc_mask(TSC_PHISTWIDTH);
        for (i32 k = 0; k < 4; ++k) {
            u8 DIR = T & 1;
            T >>= 1;
            --t->ptghist;
            t->ghist[t->ptghist & (TSC_HISTBUFFERLENGTH - 1)] = DIR;
            for (i32 i = 1; i <= TSC_NHIST; ++i) {
                tsc_fold_update(&t->ch_i[i],    t->ghist, t->ptghist);
                tsc_fold_update(&t->ch_t[0][i], t->ghist, t->ptghist);
                tsc_fold_update(&t->ch_t[1][i], t->ghist, t->ptghist);
            }
        }

        t->Numero   = 0;
        t->PCBLOCK  = taken ? branchTarget : PCBRANCH + 1;
        t->PCBLOCK ^= t->PCBLOCK >> 4;
    } else {
        ++t->Numero;
    }

    t->BHIST    = t->BrIMLI == 0 ? t->BBHIST : ((t->BBHIST & 15) + (t->BrIMLI << 6)) ^ (t->BrIMLI >> 4);
    t->F_TaIMLI = (t->TaIMLI == 0 || t->BrIMLI == t->TaIMLI) ? (u64)(i64)(i32)t->GH : t->TaIMLI;
    t->F_BrIMLI = t->BrIMLI == 0 ? t->phist : t->BrIMLI;
    // AHEAD == 0: the SC uses the histories of the current block
    t->PrevF_TaIMLI = t->F_TaIMLI;
    t->PrevF_BrIMLI = t->F_BrIMLI;
    t->PrevBHIST    = t->BHIST;
    t->PrevFHIST    = t->FHIST;
}

static void tsc_train(struct tage_sc *t, u64 PCBRANCH, u64 branchTarget, u8 brtype, b8 take)
{
    // SC: perceptron-style update on a misprediction or a low-magnitude sum, with an adaptive threshold
    b8 scpred = t->SUMSC >= 0;
    if (scpred != take || abs(t->SUMSC) < t->updatethreshold) {
        if (scpred != take) {
            if (t->updatethreshold < (1 << TSC_WIDTHRES) - 1)
                ++t->updatethreshold;
        } else {
            if (t->updatethreshold > 0)
                --t->updatethreshold;
        }
        tsc_ctrupdate(&t->BiasLMAP[tsc_ind_lmap(t)],     take, TSC_PERCWIDTH);
        tsc_ctrupdate(&t->BiasPC[tsc_ind_pc(t)],         take, TSC_PERCWIDTH);
        tsc_ctrupdate(&t->BiasPCLMAP[tsc_ind_pclmap(t)], take, TSC_PERCWIDTH);
        tsc_ctrupdate(&t->IBIAS[tsc_ind_imlita(t)],      take, TSC_PERCWIDTH);
        tsc_ctrupdate(&t->IIBIAS[tsc_ind_imlibr(t)],     take, TSC_PERCWIDTH);
        tsc_ctrupdate(&t->BBIAS[tsc_ind_bhist(t)],       take, TSC_PERCWIDTH);
        tsc_ctrupdate(&t->FBIAS[tsc_ind_fhist(t)],       take, TSC_PERCWIDTH);
    }

    // TAGE: allocate only if neither the longest match nor the PC/TAGE-output part of SC was right
    b8 ALLOC = t->HitBank < TSC_NHIST && t->LongestMatchPred != take && t->predTSC != take;
    if (t->HitBank > 0)
        if (t->TAGECONF == 0 || (tsc_random(t) & 3) == 0)
            tsc_ctrupdate(&t->CountLowConf, t->TAGECONF == 0, 7);

    // FILTERALLOCATION: is the misprediction rate above 1/9? are weak counters right at least 50% / 16/31 of the time?
    if (t->tage_pred != take || (tsc_random(t) & 31) < 4)
        tsc_ctrupdate(&t->CountMiss11, t->tage_pred != take, 8);
    if (t->HitBank > 0 && t->TAGECONF == 0) {
        for (i32 i = t->HitBank / 4; i <= TSC_NHIST / 4; ++i) {
            tsc_ctrupdate(&t->COUNT50[i], take == t->LongestMatchPred, 7);
            if (t->LongestMatchPred != take || (tsc_random(t) & 31) > 1)
                tsc_ctrupdate(&t->COUNT16_31[i], take == t->LongestMatchPred, 7);
        }
    }
    if (t->COUNT50[(t->HitBank + 1) / 4] < 0)
        ALLOC &= (tsc_random(t) & 7) == 0;
    else if (t->COUNT16_31[(t->HitBank + 1) / 4] < 0)
        ALLOC &= (tsc_random(t) & 1) == 0;

    if (ALLOC) {
        i32 MaxNALLOC   = (t->CountMiss11 < 0) + 8 * (t->CountLowConf >= 0);
        i32 NA          = 0;
        i32 Penalty     = 0;
        i32 DEP         = t->HitBank + 1;
        DEP += (tsc_random(t) & 1) == 0;
        DEP += (tsc_random(t) & 3) == 0;
        b8 First = 1;
        b8 Test  = 0;

        for (i32 i = DEP; i <= TSC_NHIST; ++i) {
            // with a high misprediction rate, rarely allocate in the tables that share physical space (T9 and up)
            if (i > 8 && !Test) {
                Test = 1;
                if (t->CountMiss11 >= 0 && (tsc_random(t) & 7) > 0)
                    break;
            }

            b8  done        = 0;
            u32 j           = tsc_random(t) % TSC_ASSOC;
            b8  REP[TSC_ASSOC]  = {0};
            b8  MOVE[TSC_ASSOC] = {0};
            u32 IREP[TSC_ASSOC] = {0};
            for (i32 J = 0; J < TSC_ASSOC; ++J) {
                j = (j + 1) % TSC_ASSOC;
                struct tsc_gentry *e = tsc_entry(t, i, j);
                if (e->u == 0) {
                    REP[j]  = 1;
                    IREP[j] = t->GGI[j][i] + j;
                } else {
                    // REPSK: make room by moving the useful entry to its alternate slot in the other way
                    IREP[j] = t->GGI[j][i] ^ (((((u32)e->tag >> 5) & 3) << (t->LOGG - 3)) + (j ^ 1));   // + binds before ^, as in the original
                    REP[j]  = t->gtable[i][IREP[j]].u == 0;
                    MOVE[j] = 1;
                }
                if (REP[j]) {
                    done = 1;
                    if (MOVE[j])
                        t->gtable[i][IREP[j]] = *e;
                    e->tag = (u16)t->GTAG[i];
                    e->u   = First;                 // FORCEU: the first allocated entry starts as useful
                    e->ctr = take ? 0 : -1;
                    ++NA;
                    if (i >= 3 || !First)
                        --MaxNALLOC;
                    First = 0;
                    i += 2;
                    i -= (tsc_random(t) & 1) == 0;
                    i += (tsc_random(t) & 1) == 0;
                    i += (tsc_random(t) & 3) == 0;
                    break;
                }
            }
            if (MaxNALLOC < 0)
                break;
            if (!done) {
                // FORCEU: occasionally demote weak entries that were marked useful at allocation
                for (u32 k = 0; k < TSC_ASSOC; ++k) {
                    struct tsc_gentry *e = tsc_entry(t, i, k);
                    if ((tsc_random(t) & 7) == 0 && tsc_weak(e->ctr) && e->u == 1)
                        --e->u;
                    struct tsc_gentry *r = &t->gtable[i][IREP[k]];
                    if ((tsc_random(t) & 7) == 0 && tsc_weak(r->ctr) && r->u == 1)
                        --r->u;
                }
                ++Penalty;
            }
        }

        // smart u reset when allocation keeps failing (PROTECTRECENTALLOCUSEFUL weights)
        t->TICKH += 2 * Penalty - 3 * NA;
        t->TICK  += Penalty - (2 + 2 * (t->CountMiss11 >= 0)) * NA;
        if (t->TICKH < 0)               t->TICKH = 0;
        if (t->TICKH >= TSC_BORNTICK)   t->TICKH = TSC_BORNTICK;
        if (t->TICK < 0)                t->TICK  = 0;
        if (t->TICK >= TSC_BORNTICK) {
            for (i32 i = 1; i <= 8; ++i) {
                u64 n = (u64)TSC_ASSOC << (t->LOGG + (i <= 6));
                for (u64 k = 0; k < n; ++k)
                    if (t->gtable[i][k].u > 0)
                        --t->gtable[i][k].u;
            }
            t->TICK = t->TICKH = 0;
        }
    }

    // prediction counters
    if (t->HitBank > 0) {
        // UPDATEALTONWEAKMISP: a weak, wrong longest match also trains AltPred and HCpred
        if (t->TAGECONF == 0 && t->LongestMatchPred != take) {
            if (t->AltBank != t->HCpredBank)
                tsc_ctrupdate(&tsc_entry(t, t->AltBank, t->AltAssoc)->ctr, take, TSC_CWIDTH);
            if (t->HCpredBank > 0)
                tsc_ctrupdate(&tsc_entry(t, t->HCpredBank, t->HCpredAssoc)->ctr, take, TSC_CWIDTH);
            else
                tsc_baseupdate(t, take);
        }
        tsc_ctrupdate(&tsc_entry(t, t->HitBank, t->HitAssoc)->ctr, take, TSC_CWIDTH);
    } else {
        tsc_baseupdate(t, take);
    }

    // useful counter: uses alttaken, the second hitting entry
    if (t->LongestMatchPred != t->alttaken) {
        struct tsc_gentry *e = tsc_entry(t, t->HitBank, t->HitAssoc);
        if (t->LongestMatchPred == take) {
            if (e->u == 0)                      // PROTECTRECENTALLOCUSEFUL: survives one smart reset
                ++e->u;
            if (e->u < (1 << TSC_UWIDTH) - 1)
                ++e->u;
        } else if (e->u > 0 && t->predSC == take) {
            --e->u;
        }
    }

    tsc_history_update(t, PCBRANCH, branchTarget, brtype, take);
}

// conditional branch: predict, count the misprediction, train (immediate update)
void tage_sc_update(struct tage_sc *t, u64 pcw, u64 targetw, u8 brtype, b8 take)
{
    b8 pred = tsc_predict(t);
    t->nflushes += pred != take;
    tsc_train(t, pcw, targetw, brtype, take);
}

// unconditional branch: always taken, ends the block
void tage_sc_track_other(struct tage_sc *t, u64 pcw, u64 targetw, u8 brtype)
{
    tsc_history_update(t, pcw, targetw, brtype, 1);
}

#undef tsc_entry
#undef tsc_weak
#undef tsc_mask