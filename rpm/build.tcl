#!/bin/sh  
# \
exec tclsh "$0" "$@"

set dir [pwd]

# Keep diagnostics visible and let a failed build stop the release.
# The specs set installation modes, so staging need not change source permissions.
proc buildRpm {spec} {
  global env
  exec rpmbuild -bb --quiet --clean --target x86_64 \
    --buildroot $env(HOME)/rpmbuild/BUILDROOT $spec >@stdout 2>@stderr
}

set version 6.0.0
set name SDDSToolKit-$version
puts "Building $name RPM"

exec ./rpmdev-setuptree
exec cp -f SDDSToolKit.spec $env(HOME)/rpmbuild/SPECS/
exec rm -rf $env(HOME)/rpmbuild/BUILD/$name
exec mkdir $env(HOME)/rpmbuild/BUILD/$name
set binFiles [glob ../bin/Linux-x86_64/*]
foreach f $binFiles {
  exec cp -f $f $env(HOME)/rpmbuild/BUILD/${name}/
}
cd $env(HOME)/rpmbuild/BUILD
exec tar -cvf ../SOURCES/${name}.tar $name
exec rm -f ../SOURCES/${name}.tar.gz
exec gzip -9 ../SOURCES/${name}.tar
cd ../SPECS
buildRpm SDDSToolKit.spec
exec rm -f ../SOURCES/${name}.tar.gz


cd $dir
set name SDDSToolKit-devel-$version
puts "Building $name RPM"

if {[file exists /usr/lib/x86_64-linux-gnu]} {
    exec ../bin/Linux-x86_64/replaceText SDDSToolKit-devel.spec $env(HOME)/rpmbuild/SPECS/SDDSToolKit-devel.spec -original=/usr/lib64 -replacement=/usr/lib/x86_64-linux-gnu
} else {
    exec cp -f SDDSToolKit-devel.spec $env(HOME)/rpmbuild/SPECS/
}
exec rm -rf $env(HOME)/rpmbuild/BUILD/$name
exec mkdir $env(HOME)/rpmbuild/BUILD/$name
set libFiles [glob ../lib/Linux-x86_64/*]
foreach f $libFiles {
  exec cp -f $f $env(HOME)/rpmbuild/BUILD/${name}/
}
set incFiles [concat [glob ../include/*.h] [glob ../include/*.hpp] [glob ../include/*.f90]]
foreach f $incFiles {
  exec cp -f $f $env(HOME)/rpmbuild/BUILD/${name}/
}
cd $env(HOME)/rpmbuild/BUILD
exec tar -cvf ../SOURCES/${name}.tar $name
exec rm -f ../SOURCES/${name}.tar.gz
exec gzip -9 ../SOURCES/${name}.tar
cd ../SPECS
buildRpm SDDSToolKit-devel.spec
exec rm -f ../SOURCES/${name}.tar.gz
puts "New RPM files in ~/rpmbuild/RPMS/x86_64"
