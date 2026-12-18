/*
 *	extension.c
 *
 *	libraries loaded by pg_upgrade -e/--extension
 *
 *	Copyright (c) 2026, PostgreSQL Global Development Group
 *	src/bin/pg_upgrade/extension.c
 */

#include "postgres_fe.h"

#ifndef WIN32
#include <dlfcn.h>

/*
 * On macOS, <dlfcn.h> insists on including <stdbool.h>.  If we're not
 * using stdbool, undef bool to undo the damage.
 */
#ifndef PG_USE_STDBOOL
#ifdef bool
#undef bool
#endif
#endif
#endif							/* !WIN32 */

#include <sys/stat.h>

#include "pg_upgrade_ext.h"

typedef void (*PG_upgrade_hook_t) (void);

typedef struct
{
	const char *name;			/* as given to -e */
	PG_upgrade_hook_t check;
	PG_upgrade_hook_t transfer;
	PG_upgrade_hook_t finish;
} UpgradeExtModule;

static UpgradeExtModule *ext_modules = NULL;
static int	num_ext_modules = 0;
static bool ext_modules_loaded = false;

/*
 * add_extension_module()
 *
 *	Remember a library given to -e/--extension.
 */
void
add_extension_module(const char *name)
{
	ext_modules = pg_realloc(ext_modules,
							 (num_ext_modules + 1) * sizeof(UpgradeExtModule));
	memset(&ext_modules[num_ext_modules], 0, sizeof(UpgradeExtModule));
	ext_modules[num_ext_modules].name = pg_strdup(name);
	num_ext_modules++;
}

static bool
file_exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && !S_ISDIR(st.st_mode);
}

/*
 * Like pg_rewind: look for the name in the new cluster's pkglibdir, with and
 * without the shared library suffix, else use it as a path.
 */
static char *
expand_dynamic_library_name(const char *name)
{
	char		exec_path[MAXPGPATH];
	char		pkglib_path[MAXPGPATH];
	char		full[MAXPGPATH];

	snprintf(exec_path, sizeof(exec_path), "%s/pg_upgrade", new_cluster.bindir);
	get_pkglib_path(exec_path, pkglib_path);

	snprintf(full, sizeof(full), "%s/%s", pkglib_path, name);
	if (file_exists(full))
		return pg_strdup(full);
	snprintf(full, sizeof(full), "%s/%s%s", pkglib_path, name, DLSUFFIX);
	if (file_exists(full))
		return pg_strdup(full);
	return pg_strdup(name);
}

static void
load_extension_modules(void)
{
	if (ext_modules_loaded)
		return;
	ext_modules_loaded = true;

	for (int i = 0; i < num_ext_modules; i++)
	{
		UpgradeExtModule *module = &ext_modules[i];
		char	   *path = expand_dynamic_library_name(module->name);
		void	   *handle;

		handle = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
		if (handle == NULL)
			pg_fatal("could not load library \"%s\": %s", path, dlerror());

		module->check = (PG_upgrade_hook_t) dlsym(handle, "_PG_upgrade_check");
		module->transfer = (PG_upgrade_hook_t) dlsym(handle, "_PG_upgrade_transfer");
		module->finish = (PG_upgrade_hook_t) dlsym(handle, "_PG_upgrade_finish");
		if (!module->check && !module->transfer && !module->finish)
			pg_fatal("library \"%s\" defines none of _PG_upgrade_check, _PG_upgrade_transfer and _PG_upgrade_finish",
					 path);
		pg_log(PG_VERBOSE, "loaded library \"%s\"", path);
		pg_free(path);
	}
}

/*
 * check_extension_modules()
 *
 *	Called at the end of the cluster checks, also with --check.
 */
void
check_extension_modules(void)
{
	load_extension_modules();

	for (int i = 0; i < num_ext_modules; i++)
	{
		if (ext_modules[i].check == NULL)
			continue;
		prep_status("Checking extension library \"%s\"", ext_modules[i].name);
		ext_modules[i].check();
		check_ok();
	}
}

/*
 * transfer_extension_modules()
 *
 *	Called after transferring the relation files.
 */
void
transfer_extension_modules(void)
{
	load_extension_modules();

	for (int i = 0; i < num_ext_modules; i++)
	{
		if (ext_modules[i].transfer == NULL)
			continue;
		prep_status("Transferring files of extension library \"%s\"",
					ext_modules[i].name);
		ext_modules[i].transfer();
		check_ok();
	}
}

/*
 * finish_extension_modules()
 *
 *	Called while the new cluster runs for the last time.
 */
void
finish_extension_modules(void)
{
	load_extension_modules();

	for (int i = 0; i < num_ext_modules; i++)
	{
		if (ext_modules[i].finish == NULL)
			continue;
		prep_status("Finishing extension library \"%s\"", ext_modules[i].name);
		ext_modules[i].finish();
		check_ok();
	}
}
