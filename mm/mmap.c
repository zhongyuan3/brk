#include <arch/asm/page.h>
#include <arch/asm/vmlayout.h>
#include <arch/mm.h>
#include <arch/pgtable.h>
#include <brk/error.h>
#include <brk/fdtable.h>
#include <brk/fs.h>
#include <brk/kmalloc.h>
#include <brk/mm.h>
#include <brk/mm_types.h>
#include <brk/mutex.h>
#include <brk/pagecache.h>
#include <brk/pgalloc.h>
#include <brk/pgtable.h>
#include <brk/string.h>
#include <brk/syscall.h>
#include <brk/task.h>
#include <brk/types.h>
#include <brk/uaccess.h>
#include <uapi/errno.h>
#include <uapi/linux/mman.h>
#include <uapi/linux/stat.h>

/* Flags Linux accepts but BRK currently treats as no-ops. */
#define MMAP_IGNORED_FLAGS                                       \
	(MAP_STACK | MAP_NORESERVE | MAP_POPULATE | MAP_LOCKED | \
	 MAP_DENYWRITE | MAP_EXECUTABLE | MAP_NONBLOCK)

static bool ranges_overlap(user_addr_t a, size_t alen, user_addr_t b,
			   size_t blen)
{
	user_addr_t aend;
	user_addr_t bend;

	if (alen == 0 || blen == 0)
		return false;
	if (a > (user_addr_t)-1 - alen || b > (user_addr_t)-1 - blen)
		return true;
	aend = a + alen;
	bend = b + blen;
	return a < bend && b < aend;
}

static struct uvm_region *find_conflict(struct uvm_space *mm, user_addr_t addr,
					size_t size)
{
	struct uvm_region *r;

	list_for_each_entry(r, &mm->seg, list) {
		if (ranges_overlap(addr, size, r->addr, r->size))
			return r;
	}
	if (mm->stack->size &&
	    ranges_overlap(addr, size, mm->stack->addr, mm->stack->size))
		return mm->stack;
	if (mm->heap->size &&
	    ranges_overlap(addr, size, mm->heap->addr, mm->heap->size))
		return mm->heap;
	return NULL;
}

bool uvm_range_conflicts(struct uvm_space *mm, user_addr_t addr, size_t size)
{
	struct uvm_region *r;

	if (!mm)
		return true;

	list_for_each_entry(r, &mm->seg, list) {
		if (ranges_overlap(addr, size, r->addr, r->size))
			return true;
	}
	if (mm->stack->size &&
	    ranges_overlap(addr, size, mm->stack->addr, mm->stack->size))
		return true;
	if (mm->heap->size &&
	    ranges_overlap(addr, size, mm->heap->addr, mm->heap->size))
		return true;
	return false;
}

static user_addr_t initial_mmap_top(struct uvm_space *mm)
{
	if (mm->mmap_top)
		return mm->mmap_top;
	if (mm->stack->size)
		return mm->stack->addr;
	return USER_SPACE_SIZE_MAX - USTACK_SIZE - 33 * PAGE_SIZE;
}

static int choose_addr(struct uvm_space *mm, user_addr_t hint, size_t size,
		       int flags, user_addr_t *addr_out)
{
	user_addr_t heap_start = mm->heap->addr;
	user_addr_t top;

	if (flags & MAP_FIXED) {
		if (!hint || (hint & (PAGE_SIZE - 1)))
			return -EINVAL;
		if (hint > USER_SPACE_SIZE_MAX ||
		    size > USER_SPACE_SIZE_MAX - hint)
			return -EINVAL;
		if (hint < heap_start)
			return -ENOMEM;
		if ((mm->heap->size &&
		     ranges_overlap(hint, size, mm->heap->addr,
				    mm->heap->size)) ||
		    (mm->stack->size &&
		     ranges_overlap(hint, size, mm->stack->addr,
				    mm->stack->size)))
			return -ENOMEM;

		/*
		 * Linux MAP_FIXED replaces whatever was mapped there.  The
		 * range splitter in uvm_munmap() handles partial overlaps.
		 */
		if (uvm_munmap(mm, hint, size))
			return -ENOMEM;

		if (!mm->mmap_top || hint < mm->mmap_top)
			mm->mmap_top = hint;
		*addr_out = hint;
		return 0;
	}

	top = initial_mmap_top(mm);

	for (;;) {
		user_addr_t candidate;
		struct uvm_region *conflict;

		if (top <= size || top - size < heap_start)
			return -ENOMEM;
		candidate = top - size;
		if (candidate < heap_start)
			return -ENOMEM;

		conflict = find_conflict(mm, candidate, size);
		if (!conflict) {
			mm->mmap_top = candidate;
			*addr_out = candidate;
			return 0;
		}
		/* Retry just below the conflicting region. */
		if (conflict->addr <= candidate || conflict->addr > top)
			return -ENOMEM;
		top = conflict->addr;
	}
}

static unsigned int prot_to_pte(int prot)
{
	unsigned int flags = 0;

	if (prot & PROT_READ)
		flags |= PTE_R;
	if (prot & PROT_WRITE)
		flags |= PTE_R | PTE_W;
	if (prot & PROT_EXEC)
		flags |= PTE_X;
	return flags;
}

static int map_anon_lazy(struct uvm_space *mm, user_addr_t addr, size_t size,
			 int prot)
{
	struct uvm_region *vma = uvm_region_alloc();
	size_t nr_pages = size / PAGE_SIZE;

	if (!vma)
		return -ENOMEM;

	vma->kind = UVM_REGION_ANON;
	vma->addr = addr;
	vma->size = size;
	vma->flags = prot_to_pte(prot);
	vma->nr_pages = nr_pages;
	vma->pages = kcalloc(nr_pages, sizeof(vma->pages[0]));
	if (!vma->pages) {
		uvm_region_free(vma);
		return -ENOMEM;
	}

	list_add_tail(&vma->list, &mm->seg);
	return 0;
}

static void free_private_pages(struct page **pages, size_t nr_pages)
{
	if (!pages)
		return;
	for (size_t i = 0; i < nr_pages; ++i) {
		if (pages[i])
			page_free(pages[i], 0);
	}
	kfree(pages);
}

/*
 * Read a private file mapping into anonymous pages.  This runs without
 * uvm_space->lock because the filesystem read takes the inode rwsem, while a
 * page fault taken under that rwsem needs uvm_space->lock.
 */
static struct page **read_private_pages(struct file *fp, loff_t file_off,
					size_t nr_pages, int *err_out)
{
	struct page **pages;

	pages = kcalloc(nr_pages, sizeof(*pages));
	if (!pages) {
		*err_out = -ENOMEM;
		return NULL;
	}

	if (!fp->ops || !fp->ops->read) {
		*err_out = -EINVAL;
		kfree(pages);
		return NULL;
	}

	for (size_t i = 0; i < nr_pages; ++i) {
		struct page *pg = page_alloc(0);
		void *va;
		loff_t pos = file_off + (loff_t)(i * PAGE_SIZE);
		size_t got = 0;

		if (!pg) {
			*err_out = -ENOMEM;
			goto fail;
		}

		pages[i] = pg;
		va = (void *)page_to_virt(pg);
		memset(va, 0, PAGE_SIZE);

		while (got < PAGE_SIZE) {
			ssize_t n = fp->ops->read(fp, (char *)va + got,
						  PAGE_SIZE - got, &pos);

			if (n < 0) {
				*err_out = (int)n;
				goto fail;
			}
			if (n == 0)
				break;
			got += (size_t)n;
		}
	}

	*err_out = 0;
	return pages;

fail:
	free_private_pages(pages, nr_pages);
	return NULL;
}

static int map_region(struct uvm_space *mm, user_addr_t addr, size_t size,
		      int prot, struct page **pages)
{
	size_t nr_pages = size / PAGE_SIZE;
	struct uvm_region *vma;
	unsigned int pte_flags = prot_to_pte(prot);
	int err = 0;

	vma = uvm_region_alloc();
	if (!vma)
		return -ENOMEM;

	for (size_t i = 0; i < nr_pages; ++i) {
		if (!pte_flags)
			continue;
		err = map_user_pages(mm->pgd, addr + i * PAGE_SIZE, PAGE_SIZE,
				     page_to_phys(pages[i]), pte_flags);
		if (err) {
			while (i > 0) {
				--i;
				unmap_user_pages(mm->pgd, addr + i * PAGE_SIZE,
						 PAGE_SIZE);
			}
			uvm_region_free(vma);
			return err;
		}
	}

	vma->addr = addr;
	vma->size = size;
	vma->pages = pages;
	vma->nr_pages = nr_pages;
	vma->flags = pte_flags;
	list_add_tail(&vma->list, &mm->seg);
	return 0;
}

int uvm_mmap_anon(struct uvm_space *mm, user_addr_t hint, size_t len, int prot,
		  int flags, int fd, u64 offset, user_addr_t *addr_out)
{
	u64 size;
	user_addr_t addr = 0;
	int err;

	if (!mm || !addr_out || len == 0)
		return -EINVAL;
	(void)fd;
	if (offset != 0)
		return -EINVAL;
	if (flags & MAP_SHARED)
		return -EOPNOTSUPP;
	if (flags &
	    ~(MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MMAP_IGNORED_FLAGS))
		return -EINVAL;
	if (!(flags & MAP_ANONYMOUS) || !(flags & MAP_PRIVATE))
		return -EOPNOTSUPP;
	if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
		return -EINVAL;
	if (len > USER_SPACE_SIZE_MAX)
		return -ENOMEM;

	size = (u64)len;
	size = (size + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
	if (size == 0 || size > USER_SPACE_SIZE_MAX)
		return -ENOMEM;

	err = choose_addr(mm, hint, (size_t)size, flags, &addr);
	if (err)
		return err;

	err = map_anon_lazy(mm, addr, (size_t)size, prot);
	if (err)
		return err;

	*addr_out = addr;
	return 0;
}

int uvm_mmap_file_private(struct uvm_space *mm, user_addr_t hint, size_t len,
			  int prot, int flags, int fd, u64 offset,
			  user_addr_t *addr_out)
{
	struct file *fp;
	struct page **pages;
	size_t nr_pages;
	u64 size;
	user_addr_t addr = 0;
	loff_t file_off;
	int err;

	if (!mm || !addr_out || len == 0)
		return -EINVAL;
	if (flags & MAP_SHARED)
		return -EOPNOTSUPP;
	if (flags & MAP_ANONYMOUS)
		return -EINVAL;
	if (flags & ~(MAP_PRIVATE | MAP_FIXED | MMAP_IGNORED_FLAGS))
		return -EINVAL;
	if (!(flags & MAP_PRIVATE))
		return -EINVAL;
	if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
		return -EINVAL;
	if (fd < 0)
		return -EBADF;
	if (offset & (PAGE_SIZE - 1))
		return -EINVAL;
	if (offset > 0x7fffffffffffffffULL)
		return -EINVAL;
	if (len > USER_SPACE_SIZE_MAX)
		return -ENOMEM;

	size = (u64)len;
	size = (size + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
	if (size == 0 || size > USER_SPACE_SIZE_MAX)
		return -ENOMEM;
	if (offset > 0x7fffffffffffffffULL - size)
		return -EINVAL;

	file_off = (loff_t)offset;
	nr_pages = (size_t)size / PAGE_SIZE;

	fp = fdtable_get_file(&current_process()->fdtable, fd);
	if (IS_ERR(fp))
		return PTR_ERR(fp);

	if (!fp->inode || !S_ISREG(fp->inode->mode)) {
		err = -ENODEV;
		goto out_put;
	}
	if (!(fp->mode & FMODE_READ)) {
		err = -EACCES;
		goto out_put;
	}

	/*
	 * The file read takes the inode rwsem.  Do it before taking the mm
	 * lock: page faults take mm->lock while a filesystem read may still
	 * hold the inode rwsem.
	 */
	pages = read_private_pages(fp, file_off, nr_pages, &err);
	if (!pages)
		goto out_put;

	mutex_lock(&mm->lock);
	err = choose_addr(mm, hint, (size_t)size, flags, &addr);
	if (!err)
		err = map_region(mm, addr, (size_t)size, prot, pages);
	mutex_unlock(&mm->lock);

	if (err) {
		free_private_pages(pages, nr_pages);
		goto out_put;
	}

	*addr_out = addr;
	err = 0;

out_put:
	file_put(fp);
	return err;
}

/*
 * Extend a shared writable file before taking uvm_space->lock.  The inode
 * rwsem must not be acquired under the mm lock: generic_file_read() can hold
 * the inode rwsem while a user copy faults and needs uvm_space->lock.
 */
static int uvm_mmap_shared_prepare(int fd, size_t len, int prot, u64 offset)
{
	struct file *fp;
	struct inode *inode;
	u64 size;
	int err = 0;

	if (!(prot & PROT_WRITE))
		return 0;
	if (offset & (PAGE_SIZE - 1))
		return 0;

	size = (u64)len;
	size = (size + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
	if (size == 0 || size > USER_SPACE_SIZE_MAX)
		return 0;
	if (offset > 0x7fffffffffffffffULL - size)
		return 0;

	fp = fdtable_get_file(&current_process()->fdtable, fd);
	if (IS_ERR(fp))
		return 0;

	inode = fp->inode;
	if (inode && S_ISREG(inode->mode) && inode->mapping &&
	    (fp->mode & FMODE_WRITE) && (u64)inode->size < offset + size)
		err = file_truncate(fp, (loff_t)(offset + size));

	file_put(fp);
	return err;
}

int uvm_mmap_file_shared(struct uvm_space *mm, user_addr_t hint, size_t len,
			 int prot, int flags, int fd, u64 offset,
			 user_addr_t *addr_out)
{
	struct file *fp;
	struct inode *inode;
	struct uvm_region *vma;
	struct cached_page **cached;
	u64 size;
	user_addr_t addr = 0;
	unsigned int pte_flags;
	size_t nr_pages;
	int err = 0;

	if (!mm || !addr_out || len == 0)
		return -EINVAL;
	if (!(flags & MAP_SHARED) || (flags & (MAP_PRIVATE | MAP_ANONYMOUS)))
		return -EINVAL;
	if (flags & ~(MAP_SHARED | MAP_FIXED | MMAP_IGNORED_FLAGS))
		return -EINVAL;
	if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
		return -EINVAL;
	if (fd < 0)
		return -EBADF;
	if (offset & (PAGE_SIZE - 1))
		return -EINVAL;
	if (offset > 0x7fffffffffffffffULL)
		return -EINVAL;
	if (len > USER_SPACE_SIZE_MAX)
		return -ENOMEM;

	size = (u64)len;
	size = (size + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
	if (size == 0 || size > USER_SPACE_SIZE_MAX)
		return -ENOMEM;
	if (offset > 0x7fffffffffffffffULL - size)
		return -EINVAL;

	fp = fdtable_get_file(&current_process()->fdtable, fd);
	if (IS_ERR(fp))
		return PTR_ERR(fp);

	inode = fp->inode;
	if (!inode || !S_ISREG(inode->mode)) {
		err = -ENODEV;
		goto out_put;
	}
	if (!inode->mapping) {
		err = -EOPNOTSUPP;
		goto out_put;
	}
	if ((prot & (PROT_READ | PROT_EXEC)) && !(fp->mode & FMODE_READ)) {
		err = -EACCES;
		goto out_put;
	}
	if ((prot & PROT_WRITE) && !(fp->mode & FMODE_WRITE)) {
		err = -EACCES;
		goto out_put;
	}

	/*
	 * Shared writable mappings were extended by
	 * uvm_mmap_shared_prepare() before mm->lock was taken.
	 */
	err = choose_addr(mm, hint, (size_t)size, flags, &addr);
	if (err)
		goto out_put;

	nr_pages = (size_t)size / PAGE_SIZE;
	pte_flags = prot_to_pte(prot);

	vma = uvm_region_alloc();
	if (!vma) {
		err = -ENOMEM;
		goto out_put;
	}
	cached = kcalloc(nr_pages, sizeof(*cached));
	if (!cached) {
		uvm_region_free(vma);
		err = -ENOMEM;
		goto out_put;
	}

	vma->kind = UVM_REGION_SHARED_FILE;
	vma->addr = addr;
	vma->size = (size_t)size;
	vma->nr_pages = 0;
	vma->flags = pte_flags;
	vma->cached = cached;
	vma->inode = inode_get(inode);
	vma->file = file_get(fp);
	vma->file_offset = (loff_t)offset;

	for (size_t i = 0; i < nr_pages; i++) {
		struct cached_page *cp = read_mapping_page(
			inode->mapping, (pgoff_t)((offset >> PAGE_SHIFT) + i));

		if (IS_ERR(cp)) {
			err = PTR_ERR(cp);
			break;
		}

		cached[i] = cp;
		vma->nr_pages = i + 1;
		if (!pte_flags)
			continue;

		err = map_user_pages(mm->pgd, addr + i * PAGE_SIZE, PAGE_SIZE,
				     page_to_phys(cp->page), pte_flags);
		if (err)
			break;
	}

	if (err) {
		uvm_region_unmap_range(mm, vma, 0, vma->nr_pages);
		uvm_region_release(vma);
		goto out_put;
	}

	list_add_tail(&vma->list, &mm->seg);
	*addr_out = addr;
	err = 0;

out_put:
	file_put(fp);
	return err;
}

int uvm_munmap(struct uvm_space *mm, user_addr_t addr, size_t len)
{
	u64 size;
	user_addr_t end;
	bool changed = false;

	if (!mm || len == 0)
		return -EINVAL;
	if (addr & (PAGE_SIZE - 1))
		return -EINVAL;

	size = (u64)len;
	size = (size + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
	if (addr > USER_SPACE_SIZE_MAX || size > USER_SPACE_SIZE_MAX - addr)
		return -EINVAL;
	end = addr + size;

	struct uvm_region *r, *next;

	list_for_each_entry_safe(r, next, &mm->seg, list) {
		user_addr_t rstart = r->addr;
		user_addr_t rend = rstart + r->size;
		user_addr_t lo, hi;
		size_t off, nr;

		if (rend <= addr || rstart >= end)
			continue;

		lo = addr > rstart ? addr : rstart;
		hi = end < rend ? end : rend;
		off = (size_t)((lo - rstart) >> PAGE_SHIFT);
		nr = (size_t)((hi - lo) >> PAGE_SHIFT);
		if (nr == 0)
			continue;

		struct uvm_region *right = NULL;
		void **right_pages = NULL;
		bool split = (lo != rstart && hi != rend);
		bool shared = (r->kind == UVM_REGION_SHARED_FILE);

		if (split) {
			size_t right_nr = r->nr_pages - off - nr;

			right = uvm_region_alloc();
			if (!right)
				return -ENOMEM;
			right_pages = kcalloc(right_nr, sizeof(void *));
			if (!right_pages) {
				uvm_region_free(right);
				return -ENOMEM;
			}
		}

		uvm_region_unmap_range(mm, r, off, nr);

		if (lo == rstart && hi == rend) {
			list_del(&r->list);
			uvm_region_release(r);
		} else {
			uvm_region_free_range(r, off, nr);

			if (lo == rstart) {
				if (shared) {
					memmove(r->cached, r->cached + nr,
						(r->nr_pages - nr) *
							sizeof(r->cached[0]));
					r->file_offset += nr * PAGE_SIZE;
				} else {
					memmove(r->pages, r->pages + nr,
						(r->nr_pages - nr) *
							sizeof(r->pages[0]));
				}
				r->nr_pages -= nr;
				r->addr = hi;
				r->size -= nr * PAGE_SIZE;
			} else if (hi == rend) {
				r->nr_pages -= nr;
				r->size -= nr * PAGE_SIZE;
			} else {
				size_t right_nr = r->nr_pages - off - nr;

				right->kind = r->kind;
				right->addr = hi;
				right->size = rend - hi;
				right->nr_pages = right_nr;
				right->flags = r->flags;
				right->file_offset =
					r->file_offset + (hi - rstart);

				if (shared) {
					right->inode = inode_get(r->inode);
					right->file = file_get(r->file);
					right->cached = (struct cached_page **)
						right_pages;
					memcpy(right->cached,
					       r->cached + off + nr,
					       right_nr * sizeof(r->cached[0]));
				} else {
					right->pages =
						(struct page **)right_pages;
					memcpy(right->pages,
					       r->pages + off + nr,
					       right_nr * sizeof(r->pages[0]));
				}
				list_add(&right->list, &r->list);

				r->nr_pages = off;
				r->size = lo - rstart;
			}
		}
		changed = true;
	}

	if (changed)
		flush_tlb();
	return 0;
}

static struct uvm_region *find_region_containing(struct uvm_space *mm,
						 user_addr_t addr)
{
	struct uvm_region *r;

	list_for_each_entry(r, &mm->seg, list) {
		if (addr >= r->addr && addr - r->addr < r->size)
			return r;
	}

	/*
	 * The brk heap is not linked into ->seg, but COW faults can occur
	 * there after fork.  The stack is included so that its guard area
	 * still resolves to a permission/fault error rather than a panic.
	 */
	if (mm->heap->size && addr >= mm->heap->addr &&
	    addr - mm->heap->addr < mm->heap->size)
		return mm->heap;
	if (mm->stack->size && addr >= mm->stack->addr &&
	    addr - mm->stack->addr < mm->stack->size)
		return mm->stack;

	return NULL;
}

static pte_t *lookup_pte(struct uvm_space *mm, user_addr_t addr)
{
	pgd_t *pgde;
	p4d_t *p4de;
	pud_t *pude;
	pmd_t *pmd, *pmde;
	pte_t *pt, *pte;

	if (!mm)
		return NULL;

	pgde = pgd_offset(mm->pgd, addr);
	if (pgd_none(*pgde) || pgd_is_leaf(*pgde))
		return NULL;
	p4de = p4d_offset(pgde, addr, pgtable_phys_to_virt);
	if (p4d_none(*p4de) || p4d_is_leaf(*p4de))
		return NULL;
	pude = pud_offset(p4de, addr, pgtable_phys_to_virt);
	if (pud_none(*pude) || pud_is_leaf(*pude))
		return NULL;
	pmd = pud_to_pmd(*pude, pgtable_phys_to_virt);
	pmde = pmd_offset(pmd, addr);
	if (pmd_none(*pmde) || pmd_is_leaf(*pmde))
		return NULL;
	pt = pmd_to_pt(*pmde, pgtable_phys_to_virt);
	pte = pte_offset(pt, addr);
	if (pte_none(*pte))
		return NULL;
	return pte;
}

static bool update_present_pte(struct uvm_space *mm, user_addr_t addr,
			       unsigned int flags)
{
	pte_t *pte = lookup_pte(mm, addr);

	if (!pte)
		return false;

	/*
	 * A COW page must stay read-only even when the VMA asks for write:
	 * the next store faults and gets a private copy.  PROT_NONE clears
	 * the PTE (the caller breaks COW first).
	 */
	if (pte_flags(*pte) & PTE_COW)
		flags = (flags & ~PTE_W) | PTE_COW;

	if (flags & (PTE_R | PTE_W | PTE_X))
		pte_set_leaf(pte, pte_leaf(*pte), flags | PTE_U);
	else
		pte_clear(pte);
	return true;
}

/*
 * Replace a COW page with a private copy without changing its protection.
 * Used by mprotect(PROT_NONE), which would otherwise lose the COW marker
 * when it clears the PTE.
 */
static int cow_replace_page(struct uvm_space *mm, struct uvm_region *r,
			    size_t idx, user_addr_t addr)
{
	pte_t *pte = lookup_pte(mm, addr);
	struct page *old, *pg;
	unsigned int flags;

	if (!pte || !(pte_flags(*pte) & PTE_COW))
		return 0;
	if (r->kind != UVM_REGION_ANON || !r->pages[idx])
		return -EFAULT;

	old = r->pages[idx];
	pg = page_alloc(0);
	if (!pg)
		return -ENOMEM;

	memcpy((void *)page_to_virt(pg), (void *)page_to_virt(old), PAGE_SIZE);
	r->pages[idx] = pg;
	page_put(old);

	flags = pte_flags(*pte) & (PTE_R | PTE_X | PTE_U);
	pte_set_leaf(pte, page_to_phys(pg), flags);
	return 0;
}

static struct uvm_region *split_region_at(struct uvm_space *mm,
					  struct uvm_region *r, user_addr_t at)
{
	struct uvm_region *right;
	size_t off, right_nr;

	(void)mm;
	if (at <= r->addr || at >= r->addr + r->size)
		return ERR_PTR(-EINVAL);

	off = (size_t)((at - r->addr) >> PAGE_SHIFT);
	right_nr = r->nr_pages - off;

	right = uvm_region_alloc();
	if (!right)
		return ERR_PTR(-ENOMEM);

	right->kind = r->kind;
	right->addr = at;
	right->size = r->addr + r->size - at;
	right->flags = r->flags;
	right->file_offset = r->file_offset + (loff_t)(at - r->addr);
	right->nr_pages = right_nr;

	if (r->kind == UVM_REGION_SHARED_FILE) {
		right->inode = inode_get(r->inode);
		right->file = file_get(r->file);
		right->cached = kcalloc(right_nr, sizeof(right->cached[0]));
		if (!right->cached) {
			inode_put(right->inode);
			if (right->file)
				file_put(right->file);
			uvm_region_free(right);
			return ERR_PTR(-ENOMEM);
		}
		memcpy(right->cached, r->cached + off,
		       right_nr * sizeof(right->cached[0]));
	} else {
		right->pages = kcalloc(right_nr, sizeof(right->pages[0]));
		if (!right->pages) {
			uvm_region_free(right);
			return ERR_PTR(-ENOMEM);
		}
		memcpy(right->pages, r->pages + off,
		       right_nr * sizeof(right->pages[0]));
	}

	r->nr_pages = off;
	r->size = at - r->addr;
	list_add(&right->list, &r->list);
	return right;
}

#define UVM_PREFAULT_MAX (1024UL * PAGE_SIZE)

int uvm_prefault_user_range(struct uvm_space *mm, user_addr_t addr, size_t len,
			    bool write)
{
	user_addr_t end;
	user_addr_t page;

	if (!mm || !len)
		return 0;

	/*
	 * syscall lengths are user-controlled and may be much larger than the
	 * data the filesystem will actually return.  Fault the first few MiB;
	 * larger reads still make progress, and the remaining pages are rare
	 * enough to be handled by the normal fault path.
	 */
	if (len > UVM_PREFAULT_MAX)
		len = UVM_PREFAULT_MAX;

	end = addr + len;
	if (end < addr)
		return 0;

	for (page = addr & ~(user_addr_t)(PAGE_SIZE - 1); page < end;
	     page += PAGE_SIZE) {
		unsigned int flags = 0;
		bool need_fault;
		int err = 0;

		mutex_lock(&mm->lock);
		need_fault = !uvm_page_is_mapped(mm, page);
		if (!need_fault && write) {
			if (uvm_pte_flags(mm, page, &flags) ||
			    !(flags & PTE_W) || uvm_pte_is_cow(mm, page))
				need_fault = true;
		}
		if (need_fault)
			err = uvm_handle_fault(mm, page, write, false);
		mutex_unlock(&mm->lock);

		if (err)
			return err == -ENOMEM ? -ENOMEM : -EFAULT;
	}

	return 0;
}

int uvm_handle_fault(struct uvm_space *mm, user_addr_t addr, bool write,
		     bool instr)
{
	struct uvm_region *r;
	user_addr_t page = addr & ~(user_addr_t)(PAGE_SIZE - 1);
	unsigned int need, flags;
	unsigned long pa;
	size_t idx;
	int err;

	if (!mm)
		return -EFAULT;
	if (addr > USER_SPACE_SIZE_MAX)
		return -EFAULT;

	r = find_region_containing(mm, page);
	if (!r)
		return -EFAULT;

	idx = (size_t)((page - r->addr) >> PAGE_SHIFT);
	if (idx >= r->nr_pages)
		return -EFAULT;

	if (instr)
		need = PTE_X;
	else if (write)
		need = PTE_W;
	else
		need = PTE_R;

	if ((r->flags & need) != need)
		return -EACCES;

	/* Break COW before handing out a writable mapping. */
	if (write && r->kind == UVM_REGION_ANON) {
		pte_t *pte = lookup_pte(mm, page);

		if (pte && (pte_flags(*pte) & PTE_COW)) {
			struct page *old = r->pages[idx];
			struct page *pg;

			if (!old)
				return -EFAULT;
			pg = page_alloc(0);
			if (!pg)
				return -ENOMEM;

			memcpy((void *)page_to_virt(pg),
			       (void *)page_to_virt(old), PAGE_SIZE);
			r->pages[idx] = pg;
			page_put(old);

			pte_set_leaf(pte, page_to_phys(pg),
				     (r->flags & (PTE_R | PTE_W | PTE_X)) |
					     PTE_U);
			flush_tlb();
			return 0;
		}
	}

	if (r->kind == UVM_REGION_SHARED_FILE) {
		struct cached_page *cp = r->cached[idx];

		if (!cp)
			return -EFAULT;
		pa = page_to_phys(cp->page);
	} else {
		if (!r->pages[idx]) {
			struct page *pg = page_alloc(0);

			if (!pg)
				return -ENOMEM;
			memset((void *)page_to_virt(pg), 0, PAGE_SIZE);
			r->pages[idx] = pg;
		}
		pa = page_to_phys(r->pages[idx]);
	}

	flags = r->flags & (PTE_R | PTE_W | PTE_X);
	if (!update_present_pte(mm, page, flags)) {
		err = map_user_pages(mm->pgd, page, PAGE_SIZE, pa, flags);
		if (err)
			return err;
	}
	flush_tlb();
	return 0;
}

int uvm_mprotect(struct uvm_space *mm, user_addr_t addr, size_t len, int prot)
{
	u64 size;
	user_addr_t end;
	unsigned int pte_flags;
	struct uvm_region *r, *next;

	if (!mm || len == 0)
		return -EINVAL;
	if (addr & (PAGE_SIZE - 1))
		return -EINVAL;
	if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
		return -EINVAL;

	size = (u64)len;
	size = (size + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
	if (addr > USER_SPACE_SIZE_MAX || size > USER_SPACE_SIZE_MAX - addr)
		return -EINVAL;
	end = addr + size;
	pte_flags = prot_to_pte(prot) & (PTE_R | PTE_W | PTE_X);

	/*
	 * Split VMAs at the range boundaries so each region carries a single
	 * protection value.  Pages that have not faulted in yet simply inherit
	 * the new flags when they are finally populated.
	 */
	list_for_each_entry_safe(r, next, &mm->seg, list) {
		user_addr_t rstart = r->addr;
		user_addr_t rend = rstart + r->size;

		if (rend <= addr || rstart >= end)
			continue;

		if (rstart < addr) {
			struct uvm_region *right = split_region_at(mm, r, addr);

			if (IS_ERR(right))
				return PTR_ERR(right);
			r = right;
			rstart = r->addr;
			rend = rstart + r->size;
		}

		if (rend > end) {
			struct uvm_region *right = split_region_at(mm, r, end);

			if (IS_ERR(right))
				return PTR_ERR(right);
			rend = end;
		}

		r->flags = pte_flags;
		for (user_addr_t a = rstart; a < rend; a += PAGE_SIZE) {
			if (!pte_flags) {
				size_t idx =
					(size_t)((a - rstart) >> PAGE_SHIFT);
				int err = cow_replace_page(mm, r, idx, a);

				if (err)
					return err;
			}
			update_present_pte(mm, a, pte_flags);
		}
	}

	flush_tlb();
	return 0;
}

bool uvm_page_is_mapped(struct uvm_space *mm, user_addr_t addr)
{
	return lookup_pte(mm, addr) != NULL;
}

int uvm_cow_protect(struct uvm_space *mm, user_addr_t addr)
{
	pte_t *pte = lookup_pte(mm, addr);
	unsigned int flags;

	if (!pte)
		return -ENOENT;

	flags = pte_flags(*pte);
	if (!(flags & PTE_COW) || (flags & PTE_W))
		pte_set_leaf(pte, pte_leaf(*pte),
			     (flags & ~(PTE_W | PTE_COW)) | PTE_COW);
	return 0;
}

bool uvm_pte_is_cow(struct uvm_space *mm, user_addr_t addr)
{
	pte_t *pte = lookup_pte(mm, addr);

	return pte && (pte_flags(*pte) & PTE_COW);
}

int uvm_pte_flags(struct uvm_space *mm, user_addr_t addr, unsigned int *flags)
{
	pte_t *pte;

	if (!mm || !flags)
		return -EINVAL;

	pte = lookup_pte(mm, addr);
	if (!pte)
		return -ENOMEM;

	*flags = pte_flags(*pte) & (PTE_R | PTE_W | PTE_X);
	return 0;
}

int uvm_msync(struct uvm_space *mm, user_addr_t addr, size_t len, int flags)
{
	u64 size;
	user_addr_t end;
	bool any = false;

	if (!mm || len == 0)
		return -EINVAL;
	if (addr & (PAGE_SIZE - 1))
		return -EINVAL;
	if (flags & ~(MS_ASYNC | MS_INVALIDATE | MS_SYNC))
		return -EINVAL;
	if ((flags & MS_ASYNC) && (flags & MS_SYNC))
		return -EINVAL;

	size = (u64)len;
	size = (size + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
	if (addr > USER_SPACE_SIZE_MAX || size > USER_SPACE_SIZE_MAX - addr)
		return -EINVAL;
	end = addr + size;

	struct uvm_region *r;

	list_for_each_entry(r, &mm->seg, list) {
		user_addr_t rstart = r->addr;
		user_addr_t rend = rstart + r->size;
		user_addr_t lo, hi;
		size_t off, nr;

		if (rend <= addr || rstart >= end)
			continue;

		lo = addr > rstart ? addr : rstart;
		hi = end < rend ? end : rend;
		off = (size_t)((lo - rstart) >> PAGE_SHIFT);
		nr = (size_t)((hi - lo) >> PAGE_SHIFT);
		if (nr == 0)
			continue;

		any = true;
		if (r->kind != UVM_REGION_SHARED_FILE)
			continue;

		if ((r->flags & PTE_W) && r->file &&
		    (u64)r->inode->size < (u64)r->file_offset + r->size) {
			int err = file_truncate(
				r->file, (loff_t)(r->file_offset + r->size));

			if (err)
				return err;
		}

		for (size_t i = 0; i < nr; i++)
			cached_page_mark_dirty(r->cached[off + i]);

		if (flags & (MS_SYNC | MS_INVALIDATE)) {
			loff_t fstart = r->file_offset + (loff_t)(lo - rstart);
			loff_t fend = fstart + (loff_t)(nr * PAGE_SIZE);
			int err = page_cache_flush_range(r->inode->mapping,
							 fstart, fend);

			if (err)
				return err;
			if (flags & MS_SYNC) {
				err = sync_filesystem(r->inode->sb);
				if (err)
					return err;
			}
		}
	}

	if (!any)
		return -ENOMEM;
	return 0;
}

/*
 * Resize the brk heap.  Linux keeps mm->brk byte-granular while the mapped
 * heap is page-granular; on failure brk() returns the old break unchanged.
 */
user_addr_t uvm_brk(struct uvm_space *mm, user_addr_t newbrk)
{
	struct uvm_region *heap;
	user_addr_t oldbrk, old_end, new_end;
	size_t old_nr, new_nr;
	struct page **pages;
	bool conflict = false;
	struct uvm_region *r;

	if (!mm || !mm->heap)
		return 0;

	heap = mm->heap;
	oldbrk = mm->brk;
	if (newbrk == 0)
		return oldbrk;
	if (newbrk < heap->addr)
		return oldbrk;
	if (newbrk > USER_SPACE_SIZE_MAX - (PAGE_SIZE - 1))
		return oldbrk;

	new_end = (newbrk + PAGE_SIZE - 1) & ~(user_addr_t)(PAGE_SIZE - 1);
	old_end = heap->addr + heap->size;
	old_nr = heap->nr_pages;

	if (new_end == old_end) {
		mm->brk = newbrk;
		return newbrk;
	}

	if (new_end < old_end) {
		size_t first = (size_t)((new_end - heap->addr) >> PAGE_SHIFT);
		size_t nr = old_nr - first;

		uvm_region_unmap_range(mm, heap, first, nr);
		uvm_region_free_range(heap, first, nr);
		heap->nr_pages = first;
		heap->size = (size_t)(new_end - heap->addr);
		mm->brk = newbrk;
		return newbrk;
	}

	/* Growing: the heap must not run into an existing mmap or the stack. */
	list_for_each_entry(r, &mm->seg, list) {
		if (ranges_overlap(old_end, (size_t)(new_end - old_end),
				   r->addr, r->size)) {
			conflict = true;
			break;
		}
	}
	if (!conflict && mm->stack->size &&
	    ranges_overlap(old_end, (size_t)(new_end - old_end),
			   mm->stack->addr, mm->stack->size))
		conflict = true;
	if (conflict)
		return oldbrk;

	new_nr = (size_t)((new_end - heap->addr) >> PAGE_SHIFT);
	pages = kcalloc(new_nr, sizeof(*pages));
	if (!pages)
		return oldbrk;
	if (heap->pages && old_nr)
		memcpy(pages, heap->pages, old_nr * sizeof(*pages));
	kfree(heap->pages);
	heap->pages = pages;
	heap->nr_pages = new_nr;
	heap->size = (size_t)(new_end - heap->addr);
	mm->brk = newbrk;
	return newbrk;
}

/* ---- syscall entry points ---- */

long sys_brk(const struct syscall_ctx *ctx)
{
	struct uvm_space *mm = current_process()->mm;
	user_addr_t newbrk = syscall_arg_user(ctx, 0);
	user_addr_t ret;

	if (!mm)
		return -EFAULT;

	mutex_lock(&mm->lock);
	ret = uvm_brk(mm, newbrk);
	mutex_unlock(&mm->lock);
	return (long)ret;
}

long sys_mmap(const struct syscall_ctx *ctx)
{
	struct uvm_space *mm = current_process()->mm;
	user_addr_t hint = syscall_arg_raw(ctx, 0);
	size_t len = (size_t)syscall_arg_raw(ctx, 1);
	int prot = syscall_arg_int(ctx, 2);
	int flags = syscall_arg_int(ctx, 3);
	int fd = syscall_arg_int(ctx, 4);
	u64 offset = syscall_arg_raw(ctx, 5);
	user_addr_t addr = 0;
	int err;

	if (!mm)
		return -EFAULT;

	if (flags & MAP_ANONYMOUS) {
		if (flags & MAP_SHARED)
			return -EOPNOTSUPP;
		mutex_lock(&mm->lock);
		err = uvm_mmap_anon(mm, hint, len, prot, flags, fd, offset,
				    &addr);
		mutex_unlock(&mm->lock);
	} else if (flags & MAP_SHARED) {
		if (!(flags & (MAP_PRIVATE | MAP_ANONYMOUS))) {
			err = uvm_mmap_shared_prepare(fd, len, prot, offset);
			if (err)
				return (u64)(long)err;
		}
		mutex_lock(&mm->lock);
		err = uvm_mmap_file_shared(mm, hint, len, prot, flags, fd,
					   offset, &addr);
		mutex_unlock(&mm->lock);
	} else {
		/* Takes mm->lock internally after reading the file. */
		err = uvm_mmap_file_private(mm, hint, len, prot, flags, fd,
					    offset, &addr);
	}
	if (err)
		return (u64)(long)err;
	return addr;
}

long sys_munmap(const struct syscall_ctx *ctx)
{
	struct uvm_space *mm = current_process()->mm;
	user_addr_t addr = syscall_arg_raw(ctx, 0);
	size_t len = (size_t)syscall_arg_raw(ctx, 1);
	int err;

	if (!mm)
		return -EFAULT;

	mutex_lock(&mm->lock);
	err = uvm_munmap(mm, addr, len);
	mutex_unlock(&mm->lock);
	return (u64)(long)err;
}

long sys_mprotect(const struct syscall_ctx *ctx)
{
	struct uvm_space *mm = current_process()->mm;
	user_addr_t addr = syscall_arg_raw(ctx, 0);
	size_t len = (size_t)syscall_arg_raw(ctx, 1);
	int prot = syscall_arg_int(ctx, 2);
	int err;

	if (!mm)
		return -EFAULT;

	mutex_lock(&mm->lock);
	err = uvm_mprotect(mm, addr, len, prot);
	mutex_unlock(&mm->lock);
	return (u64)(long)err;
}

long sys_msync(const struct syscall_ctx *ctx)
{
	struct uvm_space *mm = current_process()->mm;
	user_addr_t addr = syscall_arg_raw(ctx, 0);
	size_t len = (size_t)syscall_arg_raw(ctx, 1);
	int flags = syscall_arg_int(ctx, 2);
	int err;

	if (!mm)
		return -EFAULT;

	mutex_lock(&mm->lock);
	err = uvm_msync(mm, addr, len, flags);
	mutex_unlock(&mm->lock);
	return (u64)(long)err;
}

long sys_madvise(const struct syscall_ctx *ctx)
{
	user_addr_t addr = syscall_arg_raw(ctx, 0);
	size_t len = (size_t)syscall_arg_raw(ctx, 1);
	int advice = syscall_arg_int(ctx, 2);

	if (!len || (addr & (PAGE_SIZE - 1)))
		return -EINVAL;
	if (addr > USER_SPACE_SIZE_MAX || len > USER_SPACE_SIZE_MAX - addr)
		return -EINVAL;

	switch (advice) {
	case MADV_NORMAL:
	case MADV_RANDOM:
	case MADV_SEQUENTIAL:
	case MADV_WILLNEED:
	case MADV_DONTNEED:
	case MADV_FREE:
	case MADV_REMOVE:
	case MADV_DONTFORK:
	case MADV_DOFORK:
	case MADV_MERGEABLE:
	case MADV_UNMERGEABLE:
	case MADV_HUGEPAGE:
	case MADV_NOHUGEPAGE:
	case MADV_DONTDUMP:
	case MADV_DODUMP:
	case MADV_WIPEONFORK:
	case MADV_KEEPONFORK:
	case MADV_COLD:
	case MADV_PAGEOUT:
	case MADV_POPULATE_READ:
	case MADV_POPULATE_WRITE:
		/* Hints only; reclaim is not implemented yet. */
		return 0;
	default:
		return -EINVAL;
	}
}

long sys_mlock(const struct syscall_ctx *ctx)
{
	user_addr_t addr = syscall_arg_raw(ctx, 0);
	size_t len = (size_t)syscall_arg_raw(ctx, 1);

	if (!len || addr > USER_SPACE_SIZE_MAX ||
	    len > USER_SPACE_SIZE_MAX - addr)
		return -EINVAL;
	/* No swap: every mapped page is effectively resident. */
	return 0;
}

long sys_munlock(const struct syscall_ctx *ctx)
{
	return sys_mlock(ctx);
}

long sys_mlockall(const struct syscall_ctx *ctx)
{
	unsigned int flags = (unsigned int)syscall_arg_raw(ctx, 0);

	if (flags & ~(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT))
		return -EINVAL;
	return 0;
}

long sys_munlockall(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return 0;
}
