// Platform half of <jni.h> for Windows x64: the JDK on the Linux build machine only ships the Linux one.
#pragma once
#define JNIEXPORT __declspec(dllexport)
#define JNIIMPORT __declspec(dllimport)
#define JNICALL __stdcall
typedef long jint;
typedef long long jlong;
typedef signed char jbyte;
