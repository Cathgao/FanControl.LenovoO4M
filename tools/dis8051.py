# Compact 8051 disassembler tailored for IT8638E O4MCT1FA.BIN analysis
import pathlib

ec = pathlib.Path(pathlib.Path(__file__).resolve().parent.parent / 'O4MJY2EUSA' / 'O4MCT1FA.BIN').read_bytes()

# Standard 8051 opcode lengths (0x00..0xFF)
LEN = [
#0  1  2  3  4  5  6  7  8  9  A  B  C  D  E  F
 1, 2, 3, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x00
 3, 2, 3, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x10
 3, 2, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x20
 3, 2, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x30
 2, 2, 2, 3, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x40
 2, 2, 2, 3, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x50
 2, 2, 2, 3, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x60
 2, 2, 2, 1, 2, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, # 0x70
 2, 2, 2, 1, 1, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, # 0x80
 3, 2, 2, 1, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0x90
 2, 2, 2, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, # 0xA0
 2, 2, 2, 1, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, # 0xB0
 2, 2, 2, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0xC0
 2, 2, 2, 1, 1, 3, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, # 0xD0
 1, 2, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0xE0
 1, 2, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, # 0xF0
]

def fmt_op(b, pc):
    op = b[0]
    def a11(v): return ((pc + 2) & 0xF800) | (((op >> 5) & 7) << 8) | v
    def rel(v, base): return base + (v - 256 if v >= 128 else v)
    def r(n): return f'R{n}'
    if op == 0x00: return 'NOP'
    if op == 0x02: return f'LJMP  0x{b[1]<<8|b[2]:04X}'
    if op == 0x12: return f'LCALL 0x{b[1]<<8|b[2]:04X}'
    if op == 0x22: return 'RET'
    if op == 0x32: return 'RETI'
    if op & 0x1F == 0x01: return f'AJMP  0x{a11(b[1]):04X}'
    if op & 0x1F == 0x11: return f'ACALL 0x{a11(b[1]):04X}'
    if op == 0x03: return 'RR    A'
    if op == 0x13: return 'RRC   A'
    if op == 0x23: return 'RL    A'
    if op == 0x33: return 'RLC   A'
    if op == 0x04: return 'INC   A'
    if op == 0x05: return f'INC   0x{b[1]:02X}'
    if op in (0x06,0x07): return f'INC   @R{op&1}'
    if 0x08 <= op <= 0x0F: return f'INC   R{op&7}'
    if op == 0x14: return 'DEC   A'
    if op == 0x15: return f'DEC   0x{b[1]:02X}'
    if op in (0x16,0x17): return f'DEC   @R{op&1}'
    if 0x18 <= op <= 0x1F: return f'DEC   R{op&7}'
    if op == 0x10: return f'JBC   bit 0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if op == 0x20: return f'JB    bit 0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if op == 0x30: return f'JNB   bit 0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if op == 0x40: return f'JC    0x{rel(b[1],pc+2):04X}'
    if op == 0x50: return f'JNC   0x{rel(b[1],pc+2):04X}'
    if op == 0x60: return f'JZ    0x{rel(b[1],pc+2):04X}'
    if op == 0x70: return f'JNZ   0x{rel(b[1],pc+2):04X}'
    if op == 0x80: return f'SJMP  0x{rel(b[1],pc+2):04X}'
    if op == 0x73: return 'JMP   @A+DPTR'
    if op == 0x83: return 'MOVC  A, @A+PC'
    if op == 0x93: return 'MOVC  A, @A+DPTR'
    if op == 0x90: return f'MOV   DPTR, #0x{b[1]<<8|b[2]:04X}'
    if op == 0xA3: return 'INC   DPTR'
    if op == 0xA4: return 'MUL   AB'
    if op == 0x84: return 'DIV   AB'
    if op == 0xB4: return f'CJNE  A, #0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if op == 0xB5: return f'CJNE  A, 0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if op in (0xB6,0xB7): return f'CJNE  @R{op&1}, #0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if 0xB8 <= op <= 0xBF: return f'CJNE  R{op&7}, #0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if op == 0xD5: return f'DJNZ  0x{b[1]:02X}, 0x{rel(b[2],pc+3):04X}'
    if 0xD8 <= op <= 0xDF: return f'DJNZ  R{op&7}, 0x{rel(b[1],pc+2):04X}'
    if op == 0xE0: return 'MOVX  A, @DPTR'
    if op in (0xE2,0xE3): return f'MOVX  A, @R{op&1}'
    if op == 0xF0: return 'MOVX  @DPTR, A'
    if op in (0xF2,0xF3): return f'MOVX  @R{op&1}, A'
    if op == 0xE4: return 'CLR   A'
    if op == 0xE5: return f'MOV   A, 0x{b[1]:02X}'
    if op in (0xE6,0xE7): return f'MOV   A, @R{op&1}'
    if 0xE8 <= op <= 0xEF: return f'MOV   A, R{op&7}'
    if op == 0xF4: return 'CPL   A'
    if op == 0xF5: return f'MOV   0x{b[1]:02X}, A'
    if op in (0xF6,0xF7): return f'MOV   @R{op&1}, A'
    if 0xF8 <= op <= 0xFF: return f'MOV   R{op&7}, A'
    if op == 0x74: return f'MOV   A, #0x{b[1]:02X}'
    if op == 0x75: return f'MOV   0x{b[1]:02X}, #0x{b[2]:02X}'
    if op in (0x76,0x77): return f'MOV   @R{op&1}, #0x{b[1]:02X}'
    if 0x78 <= op <= 0x7F: return f'MOV   R{op&7}, #0x{b[1]:02X}'
    if op == 0x85: return f'MOV   0x{b[2]:02X}, 0x{b[1]:02X}'
    if op in (0x86,0x87): return f'MOV   0x{b[1]:02X}, @R{op&1}'
    if 0x88 <= op <= 0x8F: return f'MOV   0x{b[1]:02X}, R{op&7}'
    if op in (0xA6,0xA7): return f'MOV   @R{op&1}, 0x{b[1]:02X}'
    if 0xA8 <= op <= 0xAF: return f'MOV   R{op&7}, 0x{b[1]:02X}'
    if op == 0xC0: return f'PUSH  0x{b[1]:02X}'
    if op == 0xD0: return f'POP   0x{b[1]:02X}'
    if op == 0xC3: return 'CLR   C'
    if op == 0xD3: return 'SETB  C'
    if op == 0xB3: return 'CPL   C'
    if op == 0xC2: return f'CLR   bit 0x{b[1]:02X}'
    if op == 0xD2: return f'SETB  bit 0x{b[1]:02X}'
    if op == 0xB2: return f'CPL   bit 0x{b[1]:02X}'
    if op == 0xC4: return 'SWAP  A'
    if op == 0xD4: return 'DA    A'
    if op == 0xA2: return f'MOV   C, bit 0x{b[1]:02X}'
    if op == 0x92: return f'MOV   bit 0x{b[1]:02X}, C'
    if op == 0x82: return f'ANL   C, bit 0x{b[1]:02X}'
    if op == 0xB0: return f'ANL   C, /bit 0x{b[1]:02X}'
    if op == 0x72: return f'ORL   C, bit 0x{b[1]:02X}'
    if op == 0xA0: return f'ORL   C, /bit 0x{b[1]:02X}'
    alu = {2:'ADD', 3:'ADDC', 4:'ORL', 5:'ANL', 6:'XRL', 9:'SUBB', 0xC:'XCH'}
    hi, lo = op >> 4, op & 0xF
    if hi in alu:
        mn = alu[hi]
        if lo == 4: return f'{mn:5s} A, #0x{b[1]:02X}'
        if lo == 5: return f'{mn:5s} A, 0x{b[1]:02X}'
        if lo in (6,7): return f'{mn:5s} A, @R{lo&1}'
        if lo >= 8: return f'{mn:5s} A, R{lo&7}'
        if lo == 2: return f'{mn:5s} 0x{b[1]:02X}, A'
        if lo == 3: return f'{mn:5s} 0x{b[1]:02X}, #0x{b[2]:02X}'
    if op == 0xC5: return f'XCH   A, 0x{b[1]:02X}'
    if op == 0xD6: return 'XCHD  A, @R0'
    if op == 0xD7: return 'XCHD  A, @R1'
    return f'DB    {b.hex()}'

def disasm(start, end, title=''):
    if title: print(f'=== {title} (0x{start:04X}..0x{end:04X}) ===')
    pc = start
    while pc < end:
        l = LEN[ec[pc]]
        b = ec[pc:pc+l]
        print(f'  {pc:04X}: {b.hex(" "):8s}  {fmt_op(b, pc)}')
        pc += l

if __name__ == '__main__':
    disasm(0x439C, 0x44C8, 'EC Fan Loop 1')
    disasm(0x69B8, 0x6AE8, 'EC Fan Loop 2')

