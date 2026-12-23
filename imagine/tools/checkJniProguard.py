#!/usr/bin/env python3
# Every Java method the C++ code calls through JNI must be kept in the release
# build's shrinking rules (src/base/android/proguard/imagine.cfg): R8 drops the
# methods no Java code calls, and the app then crashes on its first JNI call.
# Checks method names declared in imagine's own Java sources and looked up from
# C++ as "name", "(signature)" pairs.
import os, re, sys

root = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
javaDir = os.path.join(root, 'imagine/src/base/android/imagine-v9/src/main/java/com/imagine')
cfgPath = os.path.join(root, 'imagine/src/base/android/proguard/imagine.cfg')
cppDirs = [os.path.join(root, d) for d in ('imagine/src', 'imagine/include', 'EmuFramework/src', 'EmuFramework/include')]

declared = set()
for name in os.listdir(javaDir):
	if not name.endswith('.java'):
		continue
	src = open(os.path.join(javaDir, name), encoding='utf-8').read()
	for m in re.finditer(r'^\s*(?:(?:public|protected|private|static|final|synchronized|native)\s+)*[\w.<>\[\], ]+?\s+(\w+)\s*\([^;{]*\)\s*(?:throws [\w., ]+)?\s*\{', src, re.M):
		declared.add(m.group(1))

cfg = open(cfgPath, encoding='utf-8').read()
kept = set(re.findall(r'\b(\w+)\s*\(', cfg))

used = {}
for d in cppDirs:
	for dirpath, _, files in os.walk(d):
		if '/build' in dirpath:
			continue
		for f in files:
			if not f.endswith(('.cc', '.hh', '.cpp', '.h')):
				continue
			path = os.path.join(dirpath, f)
			src = open(path, encoding='utf-8', errors='replace').read()
			for m in re.finditer(r'"(\w+)"\s*,\s*"\(([^"]*)\)[^"]*"', src):
				used.setdefault(m.group(1), set()).add(os.path.relpath(path, root))

missing = sorted(n for n in used if n in declared and n not in kept)
for n in missing:
	print(f'not kept in {os.path.relpath(cfgPath, root)}: {n}() used in {", ".join(sorted(used[n]))}')
if missing:
	sys.exit(1)
print(f'JNI methods kept: {len([n for n in used if n in declared])} checked')
