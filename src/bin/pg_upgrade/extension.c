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

#include <dirent.h>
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

/* Old cluster paths claimed by the libraries */
static char **claimed_paths = NULL;
static int	num_claimed_paths = 0;

/*
 * Directories of a data directory that pg_upgrade handles or that may be left
 * behind, in any version pg_upgrade upgrades from.
 */
static const char *const known_pgdata_dirs[] = {
	"base",
	"global",
	"log",						/* default log_directory */
	"pg_clog",
	"pg_commit_ts",
	"pg_dynshmem",
	"pg_log",					/* default log_directory before v10 */
	"pg_logical",
	"pg_multixact",
	"pg_notify",
	"pg_replslot",
	"pg_serial",
	"pg_snapshots",
	"pg_stat",
	"pg_stat_tmp",
	"pg_subtrans",
	"pg_tblspc",
	"pg_twophase",
	"pg_wal",
	"pg_xact",
	"pg_xlog",
	NULL
};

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

/*
 * claim_old_cluster_path()
 *
 *	Called by a library from _PG_upgrade_check() for each file or directory
 *	of the old cluster that it transfers, so that
 *	check_for_unknown_old_cluster_dirs() doesn't warn about it.
 */
void
claim_old_cluster_path(const char *path)
{
	char	   *claimed = pg_strdup(path);

	canonicalize_path(claimed);
	claimed_paths = pg_realloc(claimed_paths,
							   (num_claimed_paths + 1) * sizeof(char *));
	claimed_paths[num_claimed_paths++] = claimed;
}

static bool
is_known_old_cluster_dir(const char *path, const char *name, bool in_pgdata)
{
	if (in_pgdata)
	{
		for (const char *const *known = known_pgdata_dirs; *known; known++)
			if (strcmp(name, *known) == 0)
				return true;
	}
	else if (strspn(name, "0123456789") == strlen(name))
		return true;			/* a database directory of the tablespace */

	for (int i = 0; i < num_claimed_paths; i++)
		if (strcmp(path, claimed_paths[i]) == 0)
			return true;

	/* Some people put the new cluster or tablespaces in the old one */
	if (path_is_prefix_of_path(path, new_cluster.pgdata))
		return true;
	for (int i = 0; i < os_info.num_old_tablespaces; i++)
	{
		char		tblspc[MAXPGPATH];

		strlcpy(tblspc, os_info.old_tablespaces[i], sizeof(tblspc));
		canonicalize_path(tblspc);
		if (path_is_prefix_of_path(path, tblspc))
			return true;
	}

	return false;
}

/*
 * Report the directories of dirpath that pg_upgrade doesn't know and no
 * library claimed.  Returns the number reported.
 */
static int
report_unknown_dirs(const char *dirpath, bool in_pgdata, int nfound)
{
	DIR		   *dir;
	struct dirent *de;

	dir = opendir(dirpath);
	if (dir == NULL)
		pg_fatal("could not open directory \"%s\": %m", dirpath);

	while (errno = 0, (de = readdir(dir)) != NULL)
	{
		char		path[MAXPGPATH];
		struct stat st;

		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
			continue;

		snprintf(path, sizeof(path), "%s/%s", dirpath, de->d_name);
		canonicalize_path(path);

		/* Files are left behind as usual, e.g. configuration files */
		if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))
			continue;
		if (is_known_old_cluster_dir(path, de->d_name, in_pgdata))
			continue;

		if (nfound++ == 0)
		{
			report_status(PG_WARNING, "warning");
			pg_log(PG_WARNING, "\n"
				   "Your old cluster contains directories that pg_upgrade does not transfer.\n"
				   "If an extension keeps its data there, give its pg_upgrade library to\n"
				   "-e/--extension, or copy them to the new cluster yourself:");
		}
		pg_log(PG_WARNING, "    %s", path);
	}
	if (errno != 0)
		pg_fatal("could not read directory \"%s\": %m", dirpath);
	closedir(dir);

	return nfound;
}

/*
 * check_for_unknown_old_cluster_dirs()
 *
 *	Extensions may keep data in directories of their own, which only their
 *	library given to -e transfers.  Warn about such directories in the old
 *	data directory and tablespaces, so that a forgotten -e doesn't silently
 *	leave the data behind.
 */
void
check_for_unknown_old_cluster_dirs(void)
{
	char		old_pgdata[MAXPGPATH];
	int			nfound;

	prep_status("Checking for unknown directories in the old cluster");

	strlcpy(old_pgdata, old_cluster.pgdata, sizeof(old_pgdata));
	canonicalize_path(old_pgdata);
	nfound = report_unknown_dirs(old_pgdata, true, 0);

	for (int i = 0; i < os_info.num_old_tablespaces; i++)
	{
		char		tblspc_dir[MAXPGPATH];

		snprintf(tblspc_dir, sizeof(tblspc_dir), "%s%s",
				 os_info.old_tablespaces[i], old_cluster.tablespace_suffix);
		canonicalize_path(tblspc_dir);
		nfound = report_unknown_dirs(tblspc_dir, false, nfound);
	}

	if (nfound == 0)
		check_ok();
}
