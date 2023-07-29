#include "kernel/cpu.h"
#include "proc/sched.h"
#include "proc/pcb_life.h"
#include "memory/vm.h"
#include "memory/memlayout.h"
#include "fs/fat/fat32_mem.h"
#include "lib/sbi.h"
#include "lib/riscv.h"
#include "test.h"
#include "common.h"
#include "param.h"

void printfinit(void);
void consoleinit(void);
void timer_init();
void trapinithart(void);
void kvminit(void);
void kvminithart(void);
void plicinit(void);
void plicinithart(void);
void virtio_disk_init(void);
void binit(void);
void fileinit(void);
void vmas_init();
void mm_init();
void userinit(void);
void proc_init();
void inode_table_init(void);
void hash_tables_init(void);
void hartinit();
void pdflush_init();
void page_writeback_timer_init(void);
void disk_init(void);
void null_zero_dev_init();
void dma_init(void);
void init_socket_table();

volatile static int started = 0;
// __attribute__((aligned(16))) char stack0[4096 * NCPU];
extern char _entry[];

int debug_lock = 0;

int first_core = 1;
int first_hartid = 0;
void hart_start() {
    for (int i = 1; i < NCPU; i++) {
        if (i != first_hartid) {
            // uint64 mask = 1 << i;
            int num;
            Log("try %d", i);
            if ((num = sbi_hart_start(i, (uint64)_entry, 0)) != SBI_SUCCESS) {
                Log("fail num: %d", num);
                if (num == -6) {
                    continue;
                }
                panic("hart start failed");
            }
            Log("hart start: %d", i);
            // sbi_send_ipi(&mask);
        }
    }
}

extern uint64 bss_start[]; // Start address of .sbss section
extern uint64 bss_end[];   // End address of .bss section

static void clear_bss() {
    /* clear bss */
    for (uint64 *i = bss_start; i < bss_end; i++) {
        // if (i == (uint64 *)stack0) {
        //     i += (4096 * NCPU) / 8;
        // }
        // _printptr((uint64)i);
        *i = 0;
    }
    // memset((void *)bss_start, 0, bss_end - bss_start);
    return;
}

extern int panicked;

// void __puts(int c)
// {
//     int r;
//     //r = -(write(stdout, s, strlen(s)) < 0 || putchar('\n') < 0);
//     r = -(sbi_putchar((int)*s));
// }

void __puts(const char *s) {
    for (int i = 0; s[i]; ++i) {
        sbi_putchar(s[i]);
    }
    return;
}

char _digits[] = "0123456789ABCDEF";
void _printptr(unsigned long x) {
    char buf[30];
    int i;
    for (i = 0; i < (sizeof(unsigned long) * 2); i++, x <<= 4)
        buf[i] = _digits[x >> (sizeof(unsigned long) * 8 - 4)];
    buf[i++] = '\n';
    buf[i] = '\0';
    __puts(buf);
    sbi_putchar('\n');
}

// start() jumps here in supervisor mode on all CPUs.
void main(uint64 hartid) {
    if (first_core == 1) {
        
        // clear bss section
        _printptr((uint64)bss_start);
        _printptr((uint64)bss_end);

        clear_bss();
        first_core = 0;
        first_hartid = hartid;
        __puts("bss section cleared\n");

        if (panicked == 0) {
            sbi_putchar('~');
        }

        // int status[10] = {0};
        // for (int i = 0; i < NCPU; i++) {
        //     status[i] = sbi_hart_get_status(i);
        // }

        // console and printf
        consoleinit();
        printfinit();
                printf("hart %d starting 1\n", cpuid());
        hart_start();


        // printf("bss_start %p\n",bss_start);
        // printf("bss_end %p\n",bss_end);
        // printf("panicked = %d\n\n",panicked);
        // printf("&panicked = %p\n\n",&panicked);
        // panic("end");

        printf("\nkernel is booting\n\n");
// __printf("%p\n",&panicked);
// panic("a try");
        // __printf("%p\n",&panicked);

        null_zero_dev_init();

        hartinit();

        debug_lock = 1;

        // Memory management
        mm_init();
        
        vmas_init();

        printf("\nmemory    [ok]\n");
        // socket
        init_socket_table();
        printf("\nsocket    [ok]\n");

        // KVM
        kvminit();     // create kernel page table
        kvminithart(); // turn on paging
        printf("\nkvm       [ok]\n");

        // Proc management and Thread management
        proc_init(); // process table
        tcb_init();
        printf("\nproc      [ok]\n");

        // map init
        hash_tables_init();
        printf("\nmap       [ok]\n");

        // timer init
        timer_init();
        printf("\ntimer     [ok]\n");

        // !!! Note: trapinithart can be called after timer_init
        // Trap
        trapinithart(); // install kernel trap vector
        printf("\ntrap      [ok]\n");

        // PLIC
        plicinit();     // set up interrupt controller
        plicinithart(); // ask PLIC for device interrupts
        printf("\nPLIC      [ok]\n");

        // File System
        binit(); // buffer cache
        fileinit();
        inode_table_init();

        printf("\nfile system[ok]\n");
        // virtual disk
        disk_init();
        printf("\ndisk      [ok]\n");
        // virtio_disk_init(); // emulated hard disk

#if defined(SIFIVE_U) || defined(SIFIVE_B)
        // DMA
        dma_init();
        printf("\ndma       [ok]\n");
#endif

#ifdef SUBMIT
        printf("\nready to enter oscomp_init\n");
        extern void oscomp_init(void);
        oscomp_init();
#else
        // First user process
        userinit(); // first user process
#endif

        // pdflush kernel thread
        pdflush_init();
        __sync_synchronize();

        // nextHart = (hartid & 3) + 1;
        started = 1;
    } else {
        while (atomic_read4((int *)&started) == 0)
            ;
        // if (r_tp() == 4) {
            Log("%d", r_tp);
        // }
        __sync_synchronize();

        printf("hart %d starting\n", cpuid());
        hartinit();
        kvminithart();  // turn on paging
        trapinithart(); // install kernel trap vector
        plicinithart(); // ask PLIC for device interrupts

#if defined(SIFIVE_U) || defined(SIFIVE_B)
        // DMA
        dma_init();
#endif
    }

    thread_scheduler();
}
