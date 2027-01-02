"""A small SMOS virtual machine: runs one of the game's compiled menu scripts without the game.

Enough of the interpreter at 0x8218BF20 for the frontend's menu scripts (globals, arrays, branches, native
calls, exported functions); local calls and floats are left out and stop the run. Native functions are the caller's: a dictionary
native index -> function(*arguments); a missing one stops the run.
"""
import struct
from smos_bytecode import decode


class Array(list):
    """SMOS arrays are shared by reference; Python lists are too."""


def same(a, b):
    """Script IDs are pushed signed (op_01) and unsigned (op_02) alike: numbers are equal as 32-bit words."""
    if isinstance(a, int) and isinstance(b, int):
        return (a ^ b) & 0xFFFFFFFF == 0
    return a is b if isinstance(a, list) or isinstance(b, list) else a == b


class Vm:
    def __init__(self, script, natives):
        word = lambda p: struct.unpack_from('>I', script, p)[0]
        begin = word(12)
        self.code = {i['offset']+begin: i for i in decode(script[begin:begin+word(16)])}
        self.pc, self.natives = begin, natives
        self.stack = [None]*word(40)  # globals are the bottom of the stack
        self.pool = []
        table = word(24)

        def value(entry):
            kind = word(entry+4) & 0x7F
            if kind == 8:
                array = entry+word(entry)
                return Array(value(array+16+i*8) for i in range(word(array)))
            return struct.unpack_from('>i' if kind == 2 else '>I', script, entry)[0]
        for i in range(word(table)):
            self.pool.append(value(table+4+i*8))
        table = word(20)
        self.exports = {word(table+4+i*8): begin+word(table+8+i*8) for i in range(word(table))}

    def call(self, name):
        """What an exported function returns to another script (native 3); the script goes on where it was."""
        depth, place = len(self.stack), self.pc
        self.pc = self.exports[name]
        assert self.run()
        result, self.pc = self.stack.pop(), place
        assert len(self.stack) == depth
        return result

    def run(self, limit=100000):
        """Until the script gives up its turn (op_33), returns (op_1B) or ends; False when it ended."""
        s = self.stack
        pop = s.pop
        binary = {0x3F: lambda a, b: a*b, 0x40: lambda a, b: int(a/b), 0x42: lambda a, b: a+b, 0x43: lambda a, b: a-b,
                  0x46: lambda a, b: a < b, 0x47: lambda a, b: a <= b, 0x48: lambda a, b: a > b,
                  0x49: lambda a, b: a >= b, 0x4A: lambda a, b: same(a, b), 0x4B: lambda a, b: not same(a, b),
                  0x4C: lambda a, b: a & b, 0x4F: lambda a, b: bool(a) and bool(b), 0x50: lambda a, b: bool(a) or bool(b)}
        for _ in range(limit):
            i = self.code[self.pc]
            op, data = i['opcode'], bytes.fromhex(i['operands'])
            self.pc += i['size']
            number = int.from_bytes(data, 'big', signed=True) if data else 0
            if op == 0:
                return False
            elif op in (1, 0x51, 0x52): s.append(number)
            elif op in (2, 0x53, 0x54, 0x55, 0x56): s.append(int.from_bytes(data, 'big'))
            elif op == 4: s.append(data[:-1].decode('latin-1'))
            elif op in (6, 7, 8): s.append(s[-number])
            elif op in (0x0E, 0x0F, 0x10):
                s[len(s)-number] = s[-1]
                pop()
            elif op == 0x31: s.append(None)
            elif op == 0x17: s.append(0)
            elif op == 0x18: pop()
            elif op == 0x19: del s[len(s)-1-data[0]:]
            elif op == 0x16: del s[len(s)-data[0]:]
            elif op == 0x57: s.append(s[data[0]])
            elif op == 0x58: s.append(self.pool[data[0]])
            elif op == 0x27:
                s[number] = s[-1]
                pop()
            elif op == 0x28:
                assert data[0] == 1
                index, stored = pop(), pop()
                s[int.from_bytes(data[1:], 'big')][index] = stored
            elif op == 0x22:
                count = int.from_bytes(data[2:], 'big')
                values = Array(s[len(s)-count:])
                del s[len(s)-count:]
                s.append(values)
            elif op == 0x23:
                index, array = pop(), pop()
                if not 0 <= index < len(array):
                    raise IndexError(f'array index {index} of {len(array)} at {self.pc-1:#x}')
                s.append(array[index])
            elif op == 0x1F: s.append(len(pop()))
            elif op in (0x36, 0x37, 0x38, 0x39, 0x3B, 0x3C): pass  # conversions
            elif op == 0x3D: s.append(not pop())
            elif op in binary:
                right, left = pop(), pop()
                s.append(binary[op](left, right))
            elif op in (0x13, 0x14, 0x15):
                if op == 0x15 or bool(pop()) == (op == 0x13):
                    self.pc = i['target']+80
            elif op in (0x12, 0x32):
                count = data[0]
                arguments = s[len(s)-count:]
                del s[len(s)-count:]
                s.append(self.natives[i['native_index']](*arguments))
            elif op == 0x33:
                pop()
                return True
            elif op == 0x1B:
                return True
            else:
                raise NotImplementedError(f'opcode {op:#x} at {self.pc-i["size"]:#x}')
        raise RuntimeError('the script did not give up its turn')
