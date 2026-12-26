/*-------------------------------------------------------------------------
 *
 * pg_upgrade_ext.h
 *	  Interface for libraries loaded by pg_upgrade -e/--extension.
 *
 * Such a library lets an extension that keeps data outside of the relation
 * files pg_upgrade knows about upgrade that data too.  It defines any of the
 * functions below and may use pg_upgrade's functions and globals.
 *
 * pg_upgrade warns about directories of the old data directory and
 * tablespaces that it doesn't know.  The library claims the ones it transfers
 * by calling claim_old_cluster_path() from _PG_upgrade_check().
 *
 * Copyright (c) 2026, PostgreSQL Global Development Group
 *
 * src/bin/pg_upgrade/pg_upgrade_ext.h
 *
 *-------------------------------------------------------------------------
 */
#ifndef PG_UPGRADE_EXT_H
#define PG_UPGRADE_EXT_H

#include "pg_upgrade.h"

/* While checking the clusters, before anything is changed */
extern PGDLLEXPORT void _PG_upgrade_check(void);

/* After transferring the relation files, before the new cluster starts */
extern PGDLLEXPORT void _PG_upgrade_transfer(void);

/* While the upgraded new cluster runs for the last time under pg_upgrade */
extern PGDLLEXPORT void _PG_upgrade_finish(void);

#endif							/* PG_UPGRADE_EXT_H */
