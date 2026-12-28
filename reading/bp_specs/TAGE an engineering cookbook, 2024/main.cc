///////////////////////////////////////////////////////////////////////
//  Copyright 2015 Samsung Austin Semiconductor, LLC.                //
///////////////////////////////////////////////////////////////////////

// Description : Main file for CBP2016

#include <assert.h>
#include <map>
#include <stdlib.h>
#include <string.h>
using namespace std;

#include "bt9.h"
#include "bt9_reader.h"
#include "predictor.h"
#include "utils.h"

#define COUNTER unsigned long long

void CheckHeartBeat(UINT64 numIter)
{
    UINT64 dotInterval = 1000000;
    UINT64 lineInterval = 30 * dotInterval;

    if (numIter % dotInterval == 0) {
        printf(".");
        fflush(stdout);
    }

    if (numIter % lineInterval == 0) {
        printf("\n");
        fflush(stdout);
    }

} // void CheckHeartBeat

// usage: predictor <trace>

int main(int argc, char *argv[])
{

    if (argc != 2) {
        printf("usage: %s <trace>\n", argv[0]);
        exit(-1);
    }

    ///////////////////////////////////////////////
    // Init variables
    ///////////////////////////////////////////////

    PREDICTOR *brpred = new PREDICTOR(); // this instantiates the predictor code
                                         ///////////////////////////////////////////////
                                         // read each trace recrod, simulate until done
                                         ///////////////////////////////////////////////

    std::string trace_path;
    trace_path = argv[1];
    bt9::BT9Reader bt9_reader(trace_path);

    std::string key = "total_instruction_count:";
    std::string value;
    bt9_reader.header.getFieldValueStr(key, value);
    UINT64 total_instruction_counter = std::stoull(value, nullptr, 0);
    key = "branch_instruction_count:";
    bt9_reader.header.getFieldValueStr(key, value);
    UINT64 branch_instruction_counter = std::stoull(value, nullptr, 0);
    UINT64 numMispred = 0;

    UINT64 cond_branch_instruction_counter = 0;
    UINT64 uncond_branch_instruction_counter = 0;

    ///////////////////////////////////////////////
    // read each trace record, simulate until done
    ///////////////////////////////////////////////

    OpType opType;
    UINT64 PC;
    bool branchTaken;
    UINT64 branchTarget;
    UINT64 numIter = 0;
    UINT64 NumBranch = 0;
    UINT64 RESET = 0;

    for (auto it = bt9_reader.begin(); it != bt9_reader.end(); ++it) {
        CheckHeartBeat(++numIter);
        // #define FULL
#ifndef FULL
        if (NumBranch < 10000000)
#endif
        {

            try {
                bt9::BrClass br_class = it->getSrcNode()->brClass();

                opType = OPTYPE_ERROR;

                if ((br_class.type == bt9::BrClass::Type::UNKNOWN) && (it->getSrcNode()->brNodeIndex())) { // only fault if it isn't the first node in the graph (fake branch)
                    opType = OPTYPE_ERROR;                                                                 // sanity check
                } else if (br_class.type == bt9::BrClass::Type::RET) {
                    if (br_class.conditionality == bt9::BrClass::Conditionality::CONDITIONAL)
                        opType = OPTYPE_RET_COND;
                    else if (br_class.conditionality == bt9::BrClass::Conditionality::UNCONDITIONAL)
                        opType = OPTYPE_RET_UNCOND;
                    else {
                        opType = OPTYPE_ERROR;
                    }
                } else if (br_class.directness == bt9::BrClass::Directness::INDIRECT) {
                    if (br_class.type == bt9::BrClass::Type::CALL) {
                        if (br_class.conditionality == bt9::BrClass::Conditionality::CONDITIONAL)
                            opType = OPTYPE_CALL_INDIRECT_COND;
                        else if (br_class.conditionality == bt9::BrClass::Conditionality::UNCONDITIONAL)
                            opType = OPTYPE_CALL_INDIRECT_UNCOND;
                        else {
                            opType = OPTYPE_ERROR;
                        }
                    } else if (br_class.type == bt9::BrClass::Type::JMP) {
                        if (br_class.conditionality == bt9::BrClass::Conditionality::CONDITIONAL)
                            opType = OPTYPE_JMP_INDIRECT_COND;
                        else if (br_class.conditionality == bt9::BrClass::Conditionality::UNCONDITIONAL)
                            opType = OPTYPE_JMP_INDIRECT_UNCOND;
                        else {
                            opType = OPTYPE_ERROR;
                        }
                    } else {
                        opType = OPTYPE_ERROR;
                    }
                } else if (br_class.directness == bt9::BrClass::Directness::DIRECT) {
                    if (br_class.type == bt9::BrClass::Type::CALL) {
                        if (br_class.conditionality == bt9::BrClass::Conditionality::CONDITIONAL) {
                            opType = OPTYPE_CALL_DIRECT_COND;
                        } else if (br_class.conditionality == bt9::BrClass::Conditionality::UNCONDITIONAL) {
                            opType = OPTYPE_CALL_DIRECT_UNCOND;
                        } else {
                            opType = OPTYPE_ERROR;
                        }
                    } else if (br_class.type == bt9::BrClass::Type::JMP) {
                        if (br_class.conditionality == bt9::BrClass::Conditionality::CONDITIONAL) {
                            opType = OPTYPE_JMP_DIRECT_COND;
                        } else if (br_class.conditionality == bt9::BrClass::Conditionality::UNCONDITIONAL) {
                            opType = OPTYPE_JMP_DIRECT_UNCOND;
                        } else {
                            opType = OPTYPE_ERROR;
                        }
                    } else {
                        opType = OPTYPE_ERROR;
                    }
                } else {
                    opType = OPTYPE_ERROR;
                }
                if (opType != OPTYPE_OP)
                    NumBranch++;

                PC = it->getSrcNode()->brVirtualAddr();

                branchTaken = it->getEdge()->isTakenPath();
                branchTarget = it->getEdge()->brVirtualTarget();

                // printf("PC: %llx type: %x T %d N %d outcome: %d", PC, (UINT32)opType, it->getSrcNode()->brObservedTakenCnt(), it->getSrcNode()->brObservedNotTakenCnt(), branchTaken);

                /************************************************************************************************************/

                if (opType == OPTYPE_ERROR) {
                    if (it->getSrcNode()->brNodeIndex()) { // only fault if it isn't the first node in the graph (fake branch)
                        fprintf(stderr, "OPTYPE_ERROR\n");
                        printf("OPTYPE_ERROR\n");
                        exit(-1); // this should never happen, if it does please email CBP org chair.
                    }
                } else if (br_class.conditionality == bt9::BrClass::Conditionality::CONDITIONAL) { // JD2_17_2016 call UpdatePredictor() for all branches that decode as conditional

                    bool predDir = false;
                    uint64_t TARGET = branchTarget;
                    switch (opType) {
                    case OPTYPE_RET_UNCOND:
                    case OPTYPE_JMP_INDIRECT_UNCOND:
                    case OPTYPE_JMP_INDIRECT_COND:
                    case OPTYPE_CALL_INDIRECT_UNCOND:
                    case OPTYPE_CALL_INDIRECT_COND:
                    case OPTYPE_RET_COND:
                        TARGET = PC;
                        break;
                    }

                    predDir = brpred->GetPrediction(PC, TARGET);
                    brpred->UpdatePredictor(PC, opType, branchTaken, predDir, branchTarget);

                    if (predDir != branchTaken) {
                        numMispred++; // update mispred stats
                    }
                    cond_branch_instruction_counter++;

                } else if (br_class.conditionality == bt9::BrClass::Conditionality::UNCONDITIONAL) { // for predictors that want to track unconditional branches
                    uncond_branch_instruction_counter++;
                    brpred->TrackOtherInst(PC, opType, branchTaken, branchTarget);
                } else {
                    fprintf(stderr, "CONDITIONALITY ERROR\n");
                    printf("CONDITIONALITY ERROR\n");
                    exit(-1); // this should never happen, if it does please email CBP org chair.
                }

                /************************************************************************************************************/
            } catch (const std::out_of_range &ex) {
                std::cout << ex.what() << '\n';
                break;
            }

// #define WARM
#ifdef WARM
            if (NumBranch == 5000000) {
                numMispred = 0;
                RESET = 1;
            }
#endif
        }
#ifndef FULL
        else
            break;
#endif
    } // for (auto it = bt9_reader.begin(); it != bt9_reader.end(); ++it)

    ///////////////////////////////////////////
    // print_stats
    ///////////////////////////////////////////
    double instbybr = (double)total_instruction_counter / (double)branch_instruction_counter;
    double NUMINST = instbybr * ((RESET) ? (double)(NumBranch - 5000000) : (double)(NumBranch));

    // NUMINST = NUMINST/2.;

    // NOTE: competitors are judged solely on MISPRED_PER_1K_INST. The additional stats are just for tuning your predictors.

    printf("  TRACE \t : %s", trace_path.c_str());
    printf("  NUM_INSTRUCTIONS            \t : %10llu", total_instruction_counter);
    printf("  NUM_BR                      \t : %10llu", branch_instruction_counter - 1); // JD2_2_2016 NOTE there is a dummy branch at the beginning of the trace...
    printf("  NUM_UNCOND_BR               \t : %10llu", uncond_branch_instruction_counter);
    printf("  NUM_CONDITIONAL_BR          \t : %10llu", cond_branch_instruction_counter);
    printf("  NUM_MISPREDICTIONS          \t : %10llu", numMispred);
    //      printf("  MISPRED_PER_1K_INST         \t : %10.4f",   1000.0*(double)(numMispred)/(double)(total_instruction_counter));
    printf("  MISPRED_PER_1K_INST    \t : %10.4f", 1000.0 * (double)(numMispred) / NUMINST);
    //     PrintStat(NUMINST);

    //    printf("  XX %d YY %d ZZ %d TT %d",XX,YY,ZZ,TT);
    printf("\n");
}
