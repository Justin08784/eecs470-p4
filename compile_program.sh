#!/usr/bin/env bash
set -euo pipefail

src=${1:?usage: $0 <file.s | file.c>}
name=$(basename "${src%.*}")

CAEN=${CAEN:-0}
if [[ $CAEN == 1 ]]; then
    GCC="riscv gcc"
    OBJCOPY="riscv objcopy"
    OBJDUMP="riscv objdump"
    ELF2HEX="riscv elf2hex"
else
    GCC=riscv64-unknown-elf-gcc
    OBJCOPY=riscv64-unknown-elf-objcopy
    OBJDUMP=riscv64-unknown-elf-objdump
    ELF2HEX=elf2hex
fi

ASFLAGS="-mno-relax -march=rv32im -mabi=ilp32 -nostartfiles -Wno-main -mstrict-align"
CFLAGS="-mno-relax -march=rv32im -mabi=ilp32 -nostartfiles -std=gnu11 -mstrict-align -mno-div"
OFLAGS="-O0"
ASLINKERS=programs/compilation/aslinker.lds
LINKERS=programs/compilation/linker.lds
CRT=programs/compilation/crt.s

# Command and flag variables are expanded unquoted on purpose so that they split
# into separate arguments, as they do in Make.

mkdir -p programs/out

# compile or assemble, then link
case $src in
    *.s)
        $GCC $ASFLAGS "$src" -T "$ASLINKERS" -o "programs/out/$name.elf"
        ;;
    *.c)
        dbg=""
        if [[ ${DEBUG:-0} == 1 ]]; then
            dbg="-g"
        fi
        $GCC $dbg $CFLAGS $OFLAGS "$CRT" "$src" -T "$LINKERS" -o "programs/out/$name.elf"
        ;;
    *)
        echo "error: $src: expected a .s or .c file" >&2
        exit 1
        ;;
esac

# convert the ELF to a memory image
$OBJCOPY -O binary --pad-to 0x10000 "programs/out/$name.elf"      "programs/out/$name.bin"
$ELF2HEX 8 8192 "programs/out/$name.elf"                        > "programs/out/$name.mem"

# disassembly
$OBJDUMP  -SD -M numeric,no-aliases "programs/out/$name.elf"    > "programs/out/$name.dump_x"
$OBJDUMP  -SD -M no-aliases         "programs/out/$name.elf"    > "programs/out/$name.dump_abi"

# Make also deletes the ELF at the end of the run because it is an intermediate file. Uncomment to do the same:
# rm "programs/out/$name.elf"