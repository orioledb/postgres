# Copyright (c) 2026, PostgreSQL Global Development Group

# Tests for the warning about old cluster directories pg_upgrade doesn't know.

use strict;
use warnings FATAL => 'all';

use File::Path qw(mkpath);
use PostgreSQL::Test::Cluster;
use PostgreSQL::Test::Utils;
use Test::More;

my $old = PostgreSQL::Test::Cluster->new('old');
my $new = PostgreSQL::Test::Cluster->new('new');
$old->init();
$new->init();

# In a VPATH build, we'll be started in the source directory, but we want
# to run pg_upgrade in the build directory so that any files generated finish
# in it, like delete_old_cluster.{sh,bat}.
chdir ${PostgreSQL::Test::Utils::tmp_check};

my @check_cmd = (
	'pg_upgrade', '--no-sync', '--check',
	'--old-datadir' => $old->data_dir,
	'--new-datadir' => $new->data_dir,
	'--old-bindir' => $old->config_data('--bindir'),
	'--new-bindir' => $new->config_data('--bindir'),
	'--socketdir' => $new->host,
	'--old-port' => $old->port,
	'--new-port' => $new->port);

# Standard directories, including the default log directory, are known
mkpath($old->data_dir . '/log');
command_like(
	\@check_cmd,
	qr/Checking for unknown directories in the old cluster\s+ok/,
	'no warning for a standard data directory');

# A directory an extension could keep its data in
my $ext_dir = $old->data_dir . '/my_extension_data';
mkpath($ext_dir);
command_like(
	\@check_cmd,
	qr/Checking for unknown directories in the old cluster\s+warning.*yourself:\n\s+\Q$ext_dir\E\n/s,
	'warning for an unknown directory');

# Files are not reported
rmdir($ext_dir);
append_to_file($old->data_dir . '/my_extension_file', 'data');
command_like(
	\@check_cmd,
	qr/Checking for unknown directories in the old cluster\s+ok/,
	'no warning for an unknown file');

done_testing();
