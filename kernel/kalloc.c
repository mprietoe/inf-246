// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
} kmem;

// Copy-on-Write: contador de referencias por pagina fisica.
// Indica cuantas tablas de paginas (o usos del kernel) apuntan a
// cada pagina fisica. La pagina solo vuelve a la freelist cuando
// el contador llega exactamente a 0.
#define PA2IDX(pa) (((uint64)(pa) - KERNBASE) / PGSIZE)
struct {
  struct spinlock lock;
  int count[(PHYSTOP - KERNBASE) / PGSIZE];
} kref;

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  initlock(&kref.lock, "kref");
  freerange(end, (void *)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char *)PGROUNDUP((uint64)pa_start);
  for (; p + PGSIZE <= (char *)pa_end; p += PGSIZE) {
    kref.count[PA2IDX(p)] = 1; // kfree lo bajara a 0 y la liberara
    kfree(p);
  }
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if (((uint64)pa % PGSIZE) != 0 || (char *)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Decrementar el contador; solo liberar si nadie mas usa la pagina.
  acquire(&kref.lock);
  if (kref.count[PA2IDX(pa)] <= 0)
    panic("kfree: refcount");
  kref.count[PA2IDX(pa)] -= 1;
  if (kref.count[PA2IDX(pa)] > 0) {
    release(&kref.lock);
    return;
  }
  release(&kref.lock);

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run *)pa;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if (r)
    kmem.freelist = r->next;
  release(&kmem.lock);

  if (r) {
    acquire(&kref.lock);
    kref.count[PA2IDX(r)] = 1;
    release(&kref.lock);
    memset((char *)r, 5, PGSIZE); // fill with junk
  }
  return (void *)r;
}

// Incrementa el contador de referencias de una pagina fisica
// (usado por fork al compartir paginas COW).
void
krefinc(void *pa)
{
  if (((uint64)pa % PGSIZE) != 0 || (char *)pa < end || (uint64)pa >= PHYSTOP)
    panic("krefinc");
  acquire(&kref.lock);
  if (kref.count[PA2IDX(pa)] <= 0)
    panic("krefinc: free page");
  kref.count[PA2IDX(pa)] += 1;
  release(&kref.lock);
}

// Devuelve el contador de referencias actual de una pagina fisica.
int
krefget(void *pa)
{
  int c;
  acquire(&kref.lock);
  c = kref.count[PA2IDX(pa)];
  release(&kref.lock);
  return c;
}
