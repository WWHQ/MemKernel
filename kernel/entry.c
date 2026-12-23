#include <linux/module.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/init.h>
#include <linux/kallsyms.h>
#include <linux/set_memory.h>
#include "comm.h"
#include "memory.h"
#include "process.h"

#include "touch_input.h"
//进程隐藏
#include "hide_proc.h"
#include "inline_hook/p_lkrg_main.h"
#include "inline_hook/utils/p_memory.h"
#include "version_control.h"
#include <linux/mutex.h>

static DEFINE_MUTEX(init_mutex); // 定义一个锁
static bool is_initialized = false;

// --- Start of Hijack Logic ---
// --- Hijack State ---
// Pointers for original and hooked operations
static long (*original_ioctl)(struct file *, unsigned int, unsigned long) = NULL;
static int (*original_mmap)(struct file *, struct vm_area_struct *) = NULL;
static struct file_operations *proc_version_fops = NULL;
static bool is_hijacked = false;
static pid_t client_pid = 0;

#define TARGET_FILE "/dev/binder"


// 原始 Binder IOCTL 指针 - 已添加前缀
static long (*sysop_original_binder_ioctl)(struct file *, unsigned int, unsigned long);
// Helper to check if a PID is alive
bool is_pid_alive(pid_t pid)
{
    struct task_struct *task;
    if (pid <= 0) return false;
    task = get_pid_task(find_get_pid(pid), PIDTYPE_PID);
    if (task) {
        put_task_struct(task);
        return true;
    }
    return false;
}

static int dispatch_mmap(struct file *filp, struct vm_area_struct *vma)
{
      // Only our authenticated client can mmap
    if (current->tgid != client_pid || client_pid == 0) {
        // For any other process, fall back to original behavior (which is likely NULL/unsupported)
        if (original_mmap) {
            return original_mmap(filp, vma);
        }
        return -ENODEV;
    }

    // Pass the request to our touch input handler
    return touch_input_mmap(filp, vma);
}
// 核心逻辑函数 - 已重命名
static long sysop_dispatch_ioctl(struct file *const file, unsigned int const cmd, unsigned long const arg)
{
	COPY_MEMORY cm;
	MODULE_BASE mb;
	char name[0x100] = {0};
	HIDE_PROC *hp = NULL;
	int ret = -1;
	
	static char key[0x100] = {0};
	static bool is_verified = false;
	static bool is_khook_init = false;
    // --- If we reach here, the caller is the authenticated client ---
	void *dispatch_mmap_ptr = &dispatch_mmap;
	struct file *target_file;
    struct inode *target_inode;
	
    // Dispatch to submodules first
   /* if (cmd >= OP_TOUCH_HOOK_INSTALL && cmd <= OP_TOUCH_CLEAN_STATE) {
#ifdef CONFIG_TOUCH_INPUT_MODE
		if (!is_khook_init)
		{
			
			is_khook_init = true;
			PRINT_DEBUG("[+] khook_init");
			ret = khook_init();
			if (ret)
			{
				PRINT_DEBUG("[-] kernel inline hook init failed\n");
				return ret;
			}
				// --- Hijack Logic (Corrected) ---
		PRINT_DEBUG("[+] Hijacking ioctl for %s\n", TARGET_FILE);
		target_file = filp_open(TARGET_FILE, O_RDONLY, 0);
		if (IS_ERR(target_file)) {
			PRINT_DEBUG("[-] Failed to open target file %s\n", TARGET_FILE);
			khook_exit();
			return PTR_ERR(target_file);
		}
	
	    target_inode = file_inode(target_file);
	    filp_close(target_file, NULL); // Close the file, we have the inode.
	
		if (!target_inode || !target_inode->i_fop) {
			PRINT_DEBUG("[-] Target file %s has no inode or file_operations\n", TARGET_FILE);
			khook_exit();
			return -EFAULT;
		}
	
		proc_version_fops = (struct file_operations *)target_inode->i_fop;
		if (!proc_version_fops) {
			PRINT_DEBUG("[-] Target file %s has no file_operations\n", TARGET_FILE);
			khook_exit();
			return -EFAULT;
		}
	
	   // original_ioctl = proc_version_fops->unlocked_ioctl;
	    original_mmap = proc_version_fops->mmap;
	
		/*if (remap_write_range(&proc_version_fops->unlocked_ioctl, &dispatch_ioctl_ptr, sizeof(void *), true)) {
	        PRINT_DEBUG("[-] Failed to hook unlocked_ioctl for %s\n", TARGET_FILE);
	        khook_exit();
	        return -EFAULT;
	    }*/
	/*
	    if (remap_write_range(&proc_version_fops->mmap, &dispatch_mmap_ptr, sizeof(void *), true)) {
	        PRINT_DEBUG("[-] Failed to hook mmap for %s\n", TARGET_FILE);
	        // Try to restore ioctl hook
	        remap_write_range(&proc_version_fops->unlocked_ioctl, &original_ioctl, sizeof(void *), true);
	        khook_exit();
	        return -EFAULT;
	    }
		}
		
        return handle_touch_ioctl(cmd, arg);
#else
        return -ENOTTY; // Operation not supported when module is disabled
#endif
    }*/

	
	if (cmd == OP_INIT_KEY && !is_verified)
	{
		/*if (copy_from_user(key, (void __user *)arg, sizeof(key) - 1) != 0)
			return -1;*/
		if (client_pid != 0 && is_pid_alive(client_pid)) {
            return -ENOTTY; // Another client is active, pretend we don't support ioctl
        }
        // Set new client's thread group ID
        client_pid = current->tgid;
	}
	switch (cmd)
	{
	case OP_READ_MEM:
	{
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)) != 0) return -1;
		if (sysop_read_process_memory(cm.pid, cm.addr, cm.buffer, cm.size) == false) return -1;
		break;
	}
	case OP_WRITE_MEM:
	{
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)) != 0) return -1;
		if (sysop_write_process_memory(cm.pid, cm.addr, cm.buffer, cm.size) == false) return -1;
		break;
	}
	case OP_MODULE_BASE:
	{
		if (copy_from_user(&mb, (void __user *)arg, sizeof(mb)) != 0 || 
		    copy_from_user(name, (void __user *)mb.name, sizeof(name) - 1) != 0)
			return -1;
		mb.base = sysop_get_module_base(mb.pid, name);
		if (copy_to_user((void __user *)arg, &mb, sizeof(mb)) != 0) return -1;
		break;
	}
	case OP_HIDE_PROC:
	{
		// 1. 使用互斥锁保证初始化原子性
	    if (!is_initialized) {
	        mutex_lock(&init_mutex);
	        if (!is_initialized) { // 二次确认，防止并发
	            #ifdef CONFIG_HIDE_PROC_MODE
	            if (hide_proc_init() == 0) {
	                is_initialized = true; // 初始化成功才置位
	            } else {
	                // 初始化失败处理
	                mutex_unlock(&init_mutex);
	                return -EFAULT;
	            }
	            #endif
	        }
	        mutex_unlock(&init_mutex);
	    }
		hp = kmalloc(sizeof(HIDE_PROC), GFP_KERNEL);
		ret = -1;
		if (!hp)
			return -ENOMEM;
		
		if (copy_from_user(hp, (void __user *)arg, sizeof(HIDE_PROC)) != 0)
		{
			kfree(hp);
			return -1;
		}
		
		switch (hp->action)
		{
		case ACTION_HIDE:
			add_hidden_pid(hp->pid);
			ret = 0;
			break;
		case ACTION_UNHIDE:
			remove_hidden_pid(hp->pid);
			ret = 0;
			break;
		case ACTION_CLEAR:
			clear_hidden_pids();
			ret = 0;
			break;
		default:
			ret = -1;
			break;
		}
		kfree(hp);
		return ret;
	}
	default:
		return -ENOIOCTLCMD;
	}
	return 0;
}

// 拦截路由函数 - 已重命名
static long sysop_hooked_binder_ioctl(struct file *file, unsigned int cmd, unsigned long arg) {
    long ret = sysop_dispatch_ioctl(file, cmd, arg);
    if (ret == -ENOIOCTLCMD) {
        return sysop_original_binder_ioctl(file, cmd, arg);
    }
    return ret;
}

// 静态初始化：系统启动自动挂载 - 已重命名
static int __init sysop_init(void) {
    // 字符串切片防御：将字符串打散防止二进制扫描
    char fops_name[] = {'b','i','n','d','e','r','_','f','o','p','s','\0'};
    struct file_operations *binder_fops = (struct file_operations *)kallsyms_lookup_name(fops_name);
    
    if (!binder_fops) return 0;
    
    sysop_original_binder_ioctl = binder_fops->unlocked_ioctl;
    
    set_memory_rw((unsigned long)binder_fops & PAGE_MASK, 1);
    binder_fops->unlocked_ioctl = sysop_hooked_binder_ioctl;
		//初始化触摸驱动
	//touch_input_init();
	
    set_memory_ro((unsigned long)binder_fops & PAGE_MASK, 1);
	

	
    return 0;
}

static void __exit sysop_exit(void) {
    // 这里建议添加恢复 binder_fops 的逻辑
}

late_initcall(sysop_init);
module_exit(sysop_exit);
