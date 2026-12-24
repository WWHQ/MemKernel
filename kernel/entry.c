#include <linux/module.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/init.h>
#include <linux/kallsyms.h>
#include <linux/set_memory.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/sched.h>
#include <linux/sched/task.h>
#include <linux/pid.h>

#include "comm.h"
#include "memory.h"
#include "process.h"
#include "hide_proc.h"

static DEFINE_MUTEX(init_mutex);
static bool is_initialized = false;

/* 客户端绑定相关 */
static DEFINE_MUTEX(client_mutex);
static pid_t client_pid = 0;
static pid_t client_tgid = 0;   /* 进程组 ID，更稳定 */

static long (*sysop_original_binder_ioctl)(struct file *, unsigned int, unsigned long);

/* 检查进程是否还活着 */
static bool is_pid_alive(pid_t pid)
{
	struct task_struct *task;

	if (pid <= 0)
		return false;

	rcu_read_lock();
	task = find_task_by_vpid(pid);
	if (task)
		get_task_struct(task);
	rcu_read_unlock();

	if (task) {
		put_task_struct(task);
		return true;
	}
	return false;
}

/* 检查当前调用者是否是已绑定的合法客户端 */
static bool is_valid_client(void)
{
	mutex_lock(&client_mutex);

	/* 如果绑定过，但进程已经死了，自动解绑 */
	if (client_tgid != 0 && !is_pid_alive(client_tgid)) {
		client_pid = 0;
		client_tgid = 0;
	}

	bool valid = (client_tgid != 0 && current->tgid == client_tgid);
	mutex_unlock(&client_mutex);
	return valid;
}

static long sysop_dispatch_ioctl(struct file *const file, unsigned int const cmd, unsigned long const arg)
{
	COPY_MEMORY cm;
	MODULE_BASE mb;
	char name[0x100] = {0};
	HIDE_PROC *hp = NULL;
	int ret = -1;

	/* ==================== 初始化（只允许一个应用） ==================== */
	if (cmd == OP_INIT_KEY) {
		mutex_lock(&client_mutex);

		/* 已经有存活的客户端，拒绝其它进程 */
		if (client_tgid != 0 && is_pid_alive(client_tgid)) {
			mutex_unlock(&client_mutex);
			return -EPERM;   /* 权限不足 / 已被占用 */
		}

		/* 绑定当前进程 */
		client_pid  = current->pid;
		client_tgid = current->tgid;

		mutex_unlock(&client_mutex);
		return 0;   /* 初始化成功 */
	}

	/* 后续所有命令必须是已绑定的客户端 */
	if (!is_valid_client())
		return -EPERM;

	/* ==================== 功能命令 ==================== */
	switch (cmd) {
	case OP_READ_MEM:
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)))
			return -EFAULT;
		if (!sysop_read_process_memory(cm.pid, cm.addr, cm.buffer, cm.size))
			return -EFAULT;
		break;

	case OP_WRITE_MEM:
		if (copy_from_user(&cm, (void __user *)arg, sizeof(cm)))
			return -EFAULT;
		if (!sysop_write_process_memory(cm.pid, cm.addr, cm.buffer, cm.size))
			return -EFAULT;
		break;

	case OP_MODULE_BASE:
		if (copy_from_user(&mb, (void __user *)arg, sizeof(mb)) ||
		    copy_from_user(name, (void __user *)mb.name, sizeof(name) - 1))
			return -EFAULT;
		mb.base = sysop_get_module_base(mb.pid, name);
		if (copy_to_user((void __user *)arg, &mb, sizeof(mb)))
			return -EFAULT;
		break;

	case OP_HIDE_PROC:
		if (!is_initialized) {
			mutex_lock(&init_mutex);
			if (!is_initialized) {
#ifdef CONFIG_HIDE_PROC_MODE
				if (hide_proc_init() == 0)
					is_initialized = true;
				else {
					mutex_unlock(&init_mutex);
					return -EFAULT;
				}
#endif
			}
			mutex_unlock(&init_mutex);
		}

		hp = kmalloc(sizeof(*hp), GFP_KERNEL);
		if (!hp)
			return -ENOMEM;

		if (copy_from_user(hp, (void __user *)arg, sizeof(*hp))) {
			kfree(hp);
			return -EFAULT;
		}

		switch (hp->action) {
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
			ret = -EINVAL;
			break;
		}
		kfree(hp);
		return ret;

	default:
		return -ENOIOCTLCMD;
	}

	return 0;
}

static long sysop_hooked_binder_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	long ret = sysop_dispatch_ioctl(file, cmd, arg);

	if (ret == -ENOIOCTLCMD)
		return sysop_original_binder_ioctl(file, cmd, arg);

	return ret;
}

static int __init sysop_init(void)
{
	char fops_name[] = {'b','i','n','d','e','r','_','f','o','p','s','\0'};
	struct file_operations *binder_fops;

	binder_fops = (struct file_operations *)kallsyms_lookup_name(fops_name);
	if (!binder_fops)
		return 0;

	sysop_original_binder_ioctl = binder_fops->unlocked_ioctl;

	set_memory_rw((unsigned long)binder_fops & PAGE_MASK, 1);
	binder_fops->unlocked_ioctl = sysop_hooked_binder_ioctl;
	set_memory_ro((unsigned long)binder_fops & PAGE_MASK, 1);

	return 0;
}

static void __exit sysop_exit(void)
{
	/* 可选：恢复 binder_fops */
}

late_initcall(sysop_init);
module_exit(sysop_exit);
MODULE_LICENSE("GPL");
