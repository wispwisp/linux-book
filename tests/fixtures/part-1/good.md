# Хорошая глава

## Общая картина

Это тестовая глава. Ссылка на другую главу: [гл. 5](../part-2/05-x.md).

Цитата из ядра:

```c
// linux: kernel/fork.c
void free_task(struct task_struct *tsk)
{
#ifdef CONFIG_SECCOMP
	WARN_ON_ONCE(tsk->seccomp.filter);
#endif
	release_user_cpus_ptr(tsk);
	scs_release(tsk);
	...
	if (tsk->flags & PF_KTHREAD)
		free_kthread_struct(tsk);
	bpf_task_storage_free(tsk);
	free_task_struct(tsk);
}
```

Длинная строка (150 символов) должна переноситься:

```c
int long_line = compute(aaaaaaaaaaaaaaaaaaaaaaaaaaaa, bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb, ccccccccccccccccccccccccccccc, dddddddddddddddddd, ZZZZZZZZZZ);
```

ASCII-схема:

```text
+-----------+      ┌─────┐
│ user      │ ───> │ ker │ → └─┘
└───────────┘      └─────┘
```

Пример из файла:

```c
{{#include ../ex/hello.c}}
```

### Лабораторная работа 1

Текст.

Третье звено --- ассемблерный код входа `entry_SYSCALL_64` в файле `arch/x86/entry/entry_64.S`, а за ним `__x64_sys_openat_with_a_very_long_identifier_name` и путь `/home/user/workspace/examples/03-syscalls/very/deep/nested/directory/file_name_with_underscores.c` с `CONFIG_ARCH_HAS_SYSCALL_WRAPPER::LongCamelCaseIdentifierWithoutSeparators`.

Спецсимволы: `a<b>|c"d'`, `~^%$#`, `&{}\` и `<< >>`.
