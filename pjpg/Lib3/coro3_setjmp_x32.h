// 32-bit x86: a setjmp and a longjmp of our own, functions as the C
// library's (the callee-saved ebx, esi, edi and ebp, the stack pointer and
// the return address kept, nothing checked or mangled), which a compiler
// treats as it treats any call that returns twice. (An asm statement that
// kept eip and esp alone and clobbered ebp lost ebp where a frame needs it,
// and GCC refuses it there; GCC's __builtin_setjmp lost its resume point
// in a function whose path after it is a return.)
struct my_jmpbuf {
  uint ebx, esi, edi, ebp, esp, eip;
};

#if defined(_WIN32) || defined(__APPLE__)
#define CORO_SYM32(s) "_" #s
#else
#define CORO_SYM32(s) #s
#endif
#ifdef __ELF__
#define CORO_DEF32(s) ".globl " CORO_SYM32(s) "\n.hidden " CORO_SYM32(s) "\n.type " CORO_SYM32(s) ",@function\n" CORO_SYM32(s) ":\n"
#else
#define CORO_DEF32(s) ".globl " CORO_SYM32(s) "\n" CORO_SYM32(s) ":\n"
#endif

extern "C" __attribute__((returns_twice, cdecl)) int coro_setjmp32( my_jmpbuf* regs );
extern "C" __attribute__((noreturn, cdecl)) void coro_longjmp32( my_jmpbuf* regs, int value );

__asm__(
  ".text\n"
  CORO_DEF32(coro_setjmp32)
  "  movl 4(%esp), %eax\n"
  "  movl %ebx, 0(%eax)\n"
  "  movl %esi, 4(%eax)\n"
  "  movl %edi, 8(%eax)\n"
  "  movl %ebp, 12(%eax)\n"
  "  leal 4(%esp), %ecx\n"   // (the stack pointer the caller has after the return)
  "  movl %ecx, 16(%eax)\n"
  "  movl (%esp), %ecx\n"
  "  movl %ecx, 20(%eax)\n"
  "  xorl %eax, %eax\n"
  "  ret\n"
  CORO_DEF32(coro_longjmp32)
  "  movl 4(%esp), %edx\n"
  "  movl 8(%esp), %eax\n"
  "  movl 0(%edx), %ebx\n"
  "  movl 4(%edx), %esi\n"
  "  movl 8(%edx), %edi\n"
  "  movl 12(%edx), %ebp\n"
  "  movl 16(%edx), %esp\n"
  "  jmp *20(%edx)\n"
);

#undef jmp_buf
#undef longjmp
#undef setjmp

typedef my_jmpbuf m_jmp_buf[1];
#define jmp_buf m_jmp_buf
#define longjmp coro_longjmp32
#define setjmp  coro_setjmp32
