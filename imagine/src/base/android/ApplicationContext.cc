/*  This file is part of Imagine.

	Imagine is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Imagine is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Imagine.  If not, see <http://www.gnu.org/licenses/> */

#include <imagine/config/macros.h>
#include <imagine/base/ApplicationContext.hh>
#include <imagine/base/Application.hh>
#include <imagine/base/Timer.hh>
#include <imagine/io/PosixIO.hh>
#include <imagine/io/FileIO.hh>
#include <imagine/fs/FSUtils.hh>
#include <imagine/util/jni.hh>
#include <imagine/util/format.hh>
#include <imagine/logger/SystemLogger.hh>
#include <android/asset_manager.h>
#include <unistd.h>
#include <mutex>
import imagine.internal.android;

namespace IG
{

static SystemLogger log{"AppCtx"};
static NoopThread noopThread;

FS::PathString ApplicationContext::assetPath(const char *) const { return {}; }

FS::PathString ApplicationContext::supportPath(const char *) const
{
	if(androidSDK() < 11) // bug in pre-3.0 Android causes paths in ANativeActivity to be null
	{
		//log.info("ignoring paths from ANativeActivity due to Android 2.3 bug");
		auto env = thisThreadJniEnv();
		auto baseActivity = baseActivityObject();
		JNI::InstMethod<jstring()> filesDir{env, baseActivity, "filesDir", "()Ljava/lang/String;"};
		return FS::PathString{JNI::StringChars{env, filesDir(env, baseActivity)}};
	}
	else
		return act->internalDataPath;
}

FS::PathString ApplicationContext::storagePath(const char *) const
{
	if(androidSDK() < 19)
		return sharedStoragePath();
	else // Android 4.4+ can use external storage without write permission
		return act->externalDataPath;
}

FS::PathString ApplicationContext::cachePath(const char *) const
{
	// cacheDir() is an instance method of the activity
	auto env = thisThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jstring()> cacheDir{env, baseActivity, "cacheDir", "()Ljava/lang/String;"};
	return FS::PathString{JNI::StringChars{env, cacheDir(env, baseActivity)}};
}

FS::PathString ApplicationContext::sharedStoragePath() const
{
	auto env = thisThreadJniEnv();
	return application().sharedStoragePath(env, env->GetObjectClass(baseActivityObject()));
}

FS::PathLocation ApplicationContext::sharedStoragePathLocation() const
{
	auto path = sharedStoragePath();
	return {path, "存储媒体", "Media"};
}

FS::PathLocation AndroidApplicationContext::externalMediaPathLocation() const
{
	auto path = application().externalMediaPath(thisThreadJniEnv(), baseActivityObject());
	return {path, "应用媒体文件夹", "Media"};
}

std::vector<FS::PathLocation> ApplicationContext::rootFileLocations() const
{
	if(androidSDK() < 14)
	{
		return {sharedStoragePathLocation()};
	}
	else if(androidSDK() < 24)
	{
		FS::PathString storageDevicesPath{"/storage"};
		return
			{
				sharedStoragePathLocation(),
				{storageDevicesPath, "存储设备", "Storage"}
			};
	}
	else
	{
		std::vector<FS::PathLocation> rootLocation{sharedStoragePathLocation()};
		log.info("enumerating storage volumes");
		auto env = thisThreadJniEnv();
		auto baseActivity = baseActivityObject();
		JNI::InstMethod<jobject()> jNewStorageManagerHelper{env, baseActivity, "storageManagerHelper", "()Lcom/imagine/StorageManagerHelper;"};
		auto storageManagerHelper = jNewStorageManagerHelper(env, baseActivity);
		auto storageManagerHelperCls = env->GetObjectClass(storageManagerHelper);
		JNINativeMethod method[]
		{
			{
				"volumeEnumerated", "(JLjava/lang/String;Ljava/lang/String;)V",
				(void*)(void (*)(JNIEnv*, jobject, jlong, jstring, jstring))
				([](JNIEnv* env, jobject, jlong userData, jstring jName, jstring jPath)
				{
					auto rootLocation = (std::vector<FS::PathLocation>*)userData;
					FS::PathString path{JNI::StringChars(env, jPath)};
					FS::FileString name{JNI::StringChars(env, jName)};
					log.info("volume:{} with path:{}", name, path);
					rootLocation->emplace_back(path, name);
				})
			},
		};
		env->RegisterNatives(storageManagerHelperCls, method, std::size(method));
		JNI::ClassMethod<void(jobject, jlong)> jEnumVolumes{env, storageManagerHelperCls, "enumVolumes", "(Landroid/app/Activity;J)V"};
		jEnumVolumes(env, storageManagerHelperCls, baseActivityObject(), (jlong)&rootLocation);
		if(androidSDK() >= 30)
		{
			// Scoped storage on Android 11+: shared storage and the volumes above only list
			// other apps' files once "all files access" is granted (requested when one is
			// picked, see requestPermission()). The app's media directory is always readable.
			rootLocation.emplace_back(externalMediaPathLocation());
		}
		return rootLocation;
	}
}

FS::PathString ApplicationContext::libPath(const char *) const
{
	if(androidSDK() < 24)
	{
		auto env = thisThreadJniEnv();
		auto baseActivity = baseActivityObject();
		JNI::InstMethod<jstring()> libDir{env, baseActivity, "libDir", "()Ljava/lang/String;"};
		return FS::PathString{JNI::StringChars{env, libDir(env, baseActivity)}};
	}
	return {};
}

FileIO ApplicationContext::openFileUri(CStringView uri, OpenFlags openFlags) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return {uri, openFlags};
	return {application().openFileUriFd(thisThreadJniEnv(), baseActivityObject(), uri, openFlags), openFlags};
}

UniqueFileDescriptor ApplicationContext::openFileUriFd(CStringView uri, OpenFlags openFlags) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return PosixIO{uri, openFlags}.releaseFd();
	return application().openFileUriFd(thisThreadJniEnv(), baseActivityObject(), uri, openFlags);
}

bool ApplicationContext::fileUriExists(CStringView uri) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return FS::exists(uri);
	return application().fileUriExists(thisThreadJniEnv(), baseActivityObject(), uri);
}

WallClockTimePoint ApplicationContext::fileUriLastWriteTime(CStringView uri) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return FS::status(uri).lastWriteTime();
	return application().fileUriLastWriteTime(thisThreadJniEnv(), baseActivityObject(), uri);
}

std::string ApplicationContext::fileUriFormatLastWriteTimeLocal(CStringView uri) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return FS::formatLastWriteTimeLocal(*this, uri);
	return application().fileUriFormatLastWriteTimeLocal(thisThreadJniEnv(), baseActivityObject(), uri);
}

FS::FileString ApplicationContext::fileUriDisplayName(CStringView uri) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return FS::displayName(uri);
	return application().fileUriDisplayName(thisThreadJniEnv(), baseActivityObject(), uri);
}

FS::file_type ApplicationContext::fileUriType(CStringView uri) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return FS::status(uri).type();
	return application().fileUriType(thisThreadJniEnv(), baseActivityObject(), uri);
}

bool ApplicationContext::removeFileUri(CStringView uri) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return FS::remove(uri);
	return application().removeFileUri(thisThreadJniEnv(), baseActivityObject(), uri, false);
}

bool ApplicationContext::renameFileUri(CStringView oldUri, CStringView newUri) const
{
	if(androidSDK() < 24 || !isUri(oldUri))
		return FS::rename(oldUri, newUri);
	return application().renameFileUri(thisThreadJniEnv(), baseActivityObject(), oldUri, newUri);
}

bool ApplicationContext::createDirectoryUri(CStringView uri) const
{
	if(androidSDK() < 21 || !isUri(uri))
		return FS::create_directory(uri);
	return application().createDirectoryUri(thisThreadJniEnv(), baseActivityObject(), uri);
}

bool ApplicationContext::removeDirectoryUri(CStringView uri) const
{
	if(androidSDK() < 19 || !isUri(uri))
		return FS::remove(uri);
	return application().removeFileUri(thisThreadJniEnv(), baseActivityObject(), uri, true);
}

bool ApplicationContext::forEachInDirectoryUri(CStringView uri, DirectoryEntryDelegate del,
	FS::DirOpenFlags flags) const
{
	if(androidSDK() < 21 || !isUri(uri))
	{
		return forEachInDirectory(uri, del, flags);
	}
	return application().forEachInDirectoryUri(thisThreadJniEnv(), baseActivityObject(), uri, del, flags);
}

static jstring permissionToJString(JNIEnv *env, Permission p)
{
	switch(p)
	{
		case Permission::WRITE_EXT_STORAGE: return env->NewStringUTF("android.permission.WRITE_EXTERNAL_STORAGE");
		case Permission::COARSE_LOCATION: return env->NewStringUTF("android.permission.ACCESS_COARSE_LOCATION");
		case Permission::RECORD_AUDIO: return env->NewStringUTF("android.permission.RECORD_AUDIO");
		default: return nullptr;
	}
}

ApplicationContext::BatteryInfo ApplicationContext::batteryInfo() const
{
	auto env = thisThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jint()> jBatteryStatus{env, baseActivity, "batteryStatus", "()I"};
	auto status = jBatteryStatus(env, baseActivity);
	if(status < 0)
		return {};
	// level * 10000 + temperature in tenths of a degree
	return {.level = int(status / 10000), .temperatureC = float(status % 10000) / 10.f};
}

// one translation at a time: the answer comes on a Java thread and is handed
// to the main thread from here
static std::mutex translationMutex;
static ApplicationContext::PictureTranslationDelegate translationDelegate;
static ApplicationContext::PictureTranslation translationResult;

bool ApplicationContext::translatePicture(std::span<const uint32_t> argbPixels, int width, int height,
	PictureTranslationParams params, PictureTranslationDelegate del) const
{
	if(argbPixels.size() < size_t(width) * height || width <= 0 || height <= 0)
		return false;
	{
		std::scoped_lock lock{translationMutex};
		if(translationDelegate)
			return false; // still waiting on the last one
		translationDelegate = std::move(del);
	}
	auto env = thisThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jlong, jintArray, jint, jint, jstring, jstring, jstring, jstring)> jTranslate
		{env, baseActivity, "translatePicture", "(J[IIILjava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V"};
	auto jPixels = env->NewIntArray(width * height);
	env->SetIntArrayRegion(jPixels, 0, width * height, reinterpret_cast<const jint*>(argbPixels.data()));
	auto str = [&](std::string_view s) { return env->NewStringUTF(std::string{s}.c_str()); };
	auto jAppId = str(params.appId), jSecret = str(params.secret), jFrom = str(params.from), jTo = str(params.to);
	jTranslate(env, baseActivity, jlong(aNativeActivityPtr()), jPixels, width, height, jAppId, jSecret, jFrom, jTo);
	for(auto ref : {(jobject)jPixels, (jobject)jAppId, (jobject)jSecret, (jobject)jFrom, (jobject)jTo})
		env->DeleteLocalRef(ref);
	return true;
}

static std::mutex textInputMutex;
static ApplicationContext::TextInputDelegate textInputDelegate;
static std::optional<std::string> textInputResult;

bool ApplicationContext::inputText(std::string_view title, std::string_view hint, std::string_view initialText,
	bool multiline, TextInputDelegate del) const
{
	{
		std::scoped_lock lock{textInputMutex};
		textInputDelegate = std::move(del);
	}
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jlong, jstring, jstring, jstring, jboolean)> jInputText
		{env, baseActivity, "inputText", "(JLjava/lang/String;Ljava/lang/String;Ljava/lang/String;Z)V"};
	auto str = [&](std::string_view s) { return env->NewStringUTF(std::string{s}.c_str()); };
	auto jTitle = str(title), jHint = str(hint), jInitial = str(initialText);
	jInputText(env, baseActivity, jlong(aNativeActivityPtr()), jTitle, jHint, jInitial, multiline);
	for(auto ref : {jTitle, jHint, jInitial})
		env->DeleteLocalRef(ref);
	return true;
}

void deliverTextInput(ApplicationContext ctx, std::optional<std::string> text)
{
	{
		std::scoped_lock lock{textInputMutex};
		textInputResult = std::move(text);
	}
	ctx.runOnMainThread([](ApplicationContext ctx)
	{
		ApplicationContext::TextInputDelegate del;
		std::optional<std::string> res;
		{
			std::scoped_lock lock{textInputMutex};
			del = std::move(textInputDelegate);
			textInputDelegate = {};
			res = std::move(textInputResult);
		}
		if(del)
			del(ctx, std::move(res));
	});
}

void deliverPictureTranslation(ApplicationContext ctx, ApplicationContext::PictureTranslation result)
{
	{
		std::scoped_lock lock{translationMutex};
		translationResult = std::move(result);
	}
	ctx.runOnMainThread([](ApplicationContext ctx)
	{
		ApplicationContext::PictureTranslationDelegate del;
		ApplicationContext::PictureTranslation res;
		{
			std::scoped_lock lock{translationMutex};
			del = std::move(translationDelegate);
			translationDelegate = {};
			res = std::move(translationResult);
		}
		if(del)
			del(ctx, std::move(res));
	});
}

bool ApplicationContext::usesPermission(Permission p) const
{
	if(androidSDK() < 23)
		return false;
	if(p == Permission::RECORD_AUDIO)
		return true;
	if(androidSDK() >= 30) // WRITE_EXT_STORAGE maps to "all files access", see BaseActivity.requestPermission()
		return p == Permission::WRITE_EXT_STORAGE;
	return true;
}

bool ApplicationContext::permissionIsRestricted(Permission p) const
{
	return p == Permission::WRITE_EXT_STORAGE ? androidSDK() >= 30 : false;
}

bool ApplicationContext::requestPermission(Permission p)
{
	if(androidSDK() < 23)
		return false;
	auto env = mainThreadJniEnv();
	auto permissionJStr = permissionToJString(env, p);
	if(!permissionJStr)
		return false;
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jboolean(jstring)> requestPermission{env, baseActivity, "requestPermission", "(Ljava/lang/String;)Z"};
	return requestPermission(env, baseActivity, permissionJStr);
}

bool ApplicationContext::hasPermission(Permission p) const
{
	if(androidSDK() < 23)
		return true;
	auto env = mainThreadJniEnv();
	auto permissionJStr = permissionToJString(env, p);
	if(!permissionJStr)
		return false;
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jboolean(jstring)> jHasPermission{env, baseActivity, "hasPermission", "(Ljava/lang/String;)Z"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jHasPermission)
	{
		env->ExceptionClear();
		env->DeleteLocalRef(permissionJStr);
		return false;
	}
	bool granted = jHasPermission(env, baseActivity, permissionJStr);
	env->DeleteLocalRef(permissionJStr);
	return granted;
}

JNIEnv *AndroidApplicationContext::mainThreadJniEnv() const
{
	assume(mainThreadId == gettid());
	return act->env;
}

jobject AndroidApplicationContext::baseActivityObject() const
{
	return act->clazz;
}

AAssetManager *AndroidApplicationContext::aAssetManager() const
{
	return act->assetManager;
}

bool ApplicationContext::hasHardwareNavButtons() const
{
	return application().hasHardwareNavButtons();
}

int32_t ApplicationContext::androidSDK() const
{
	#ifdef ANDROID_COMPAT_API
	static_assert(__ANDROID_API__ <= 21, "Compiling with ANDROID_COMPAT_API and API higher than 21");
	#endif
	return std::max(ANDROID_MIN_API, act->sdkVersion);
}

void ApplicationContext::setOnSystemOrientationChanged(SystemOrientationChangedDelegate del)
{
	application().setOnSystemOrientationChanged(del);
}

bool ApplicationContext::systemAnimatesWindowRotation() const
{
	return application().systemAnimatesWindowRotation();
}

JNIEnv* AndroidApplicationContext::thisThreadJniEnv() const
{
	return application().thisThreadJniEnv();
}

void ApplicationContext::setIdleDisplayPowerSave(bool on)
{
	application().setIdleDisplayPowerSave(mainThreadJniEnv(), baseActivityObject(), on);
}

void ApplicationContext::endIdleByUserActivity()
{
	application().endIdleByUserActivity(*this);
}

void ApplicationContext::setSysUIStyle(SystemUIStyleFlags flags)
{
	return application().setSysUIStyle(mainThreadJniEnv(), baseActivityObject(), androidSDK(), flags);
}

bool ApplicationContext::hasTranslucentSysUI() const
{
	return androidSDK() >= 19;
}

bool ApplicationContext::hasDisplayCutout() const { return application().hasDisplayCutout(); }

bool ApplicationContext::hasSustainedPerformanceMode() const { return androidSDK() >= 24 && application().hasSustainedPerformanceMode(); }

void ApplicationContext::setSustainedPerformanceMode(bool on)
{
	if(!hasSustainedPerformanceMode())
		return;
	log.info("set sustained performance mode:{}", on);
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jboolean)> jSetSustainedPerformanceMode{env, baseActivity, "setSustainedPerformanceMode", "(Z)V"};
	jSetSustainedPerformanceMode(env, baseActivity, on);
}

void AndroidApplicationContext::setNoopThreadActive(bool on)
{
	auto &ctx = *static_cast<ApplicationContext*>(this);
	if(on && ctx.isRunning())
	{
		if(noopThread)
			return;
		ctx.addOnExit(
			[](ApplicationContext, bool)
			{
				noopThread.stop();
				return false;
			}, -1000);
		noopThread.start();
	}
	else
	{
		noopThread.stop();
	}
}

SensorValues ApplicationContext::remapSensorValuesForDeviceRotation(SensorValues v) const
{
	switch(application().currentRotation())
	{
		case Rotation::ANY:
		case Rotation::UP: return v;
		case Rotation::RIGHT: return {-v[1], v[0], v[2]};
		case Rotation::DOWN: return {v[0], -v[1], v[2]};
		case Rotation::LEFT: return {v[1], v[0], v[2]};
	}
	unreachable();
}

std::string AndroidApplicationContext::androidBuildDevice() const
{
	auto env = mainThreadJniEnv();
	return application().androidBuildDevice(env, env->GetObjectClass(baseActivityObject()));
}

bool ApplicationContext::packageIsInstalled(CStringView name) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jboolean(jstring)> jPackageIsInstalled{env, baseActivity, "packageIsInstalled", "(Ljava/lang/String;)Z"};
	return jPackageIsInstalled(env, baseActivity, env->NewStringUTF(name));
}

void ApplicationContext::exitWithMessage(int exitVal, const char *msg)
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jstring)> jMakeErrorPopup{env, baseActivity, "makeErrorPopup", "(Ljava/lang/String;)V"};
	jMakeErrorPopup(env, baseActivity, env->NewStringUTF(msg));
	auto exitTimer = new Timer{{.debugLabel = "exitTimer"}, [=]{ std::exit(exitVal); }};
	exitTimer->runIn(Seconds{3});
}

void ApplicationContext::setOnDeviceOrientationChanged(DeviceOrientationChangedDelegate)
{
	// TODO
}

void ApplicationContext::flushSystemInputEvents()
{
	application().flushSystemInputEvents();
}

void ApplicationContext::addNotification(CStringView onShow, CStringView title, CStringView message)
{
	return application().addNotification(mainThreadJniEnv(), baseActivityObject(), onShow, title, message);
}

void ApplicationContext::addLauncherIcon(CStringView name, CStringView path)
{
	log.info("adding launcher icon:{}, for location:{}", name, path);
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jstring, jstring)> jAddViewShortcut{env, baseActivity, "addViewShortcut", "(Ljava/lang/String;Ljava/lang/String;)V"};
	jAddViewShortcut(env, baseActivity, env->NewStringUTF(name), env->NewStringUTF(path));
}

bool ApplicationContext::shareFiles(std::span<const std::string> names, std::string_view mimeType) const
{
	if(names.empty())
		return false;
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jboolean(jobjectArray, jstring)> jShareFiles{env, baseActivity, "shareFiles", "([Ljava/lang/String;Ljava/lang/String;)Z"};
	auto jNames = env->NewObjectArray(names.size(), env->FindClass("java/lang/String"), nullptr);
	for(size_t i = 0; i < names.size(); i++)
	{
		auto jName = env->NewStringUTF(names[i].c_str());
		env->SetObjectArrayElement(jNames, i, jName);
		env->DeleteLocalRef(jName);
	}
	auto jMime = env->NewStringUTF(std::string{mimeType}.c_str());
	bool ok = jShareFiles(env, baseActivity, jNames, jMime);
	if(env->ExceptionCheck())
	{
		env->ExceptionClear();
		ok = false;
	}
	env->DeleteLocalRef(jNames);
	env->DeleteLocalRef(jMime);
	return ok;
}

void ApplicationContext::setBackgroundService(bool on, std::string_view title, std::string_view text) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jboolean, jstring, jstring)> jSetBackgroundService{env, baseActivity,
		"setBackgroundService", "(ZLjava/lang/String;Ljava/lang/String;)V"};
	auto jTitle = env->NewStringUTF(std::string{title}.c_str());
	auto jText = env->NewStringUTF(std::string{text}.c_str());
	jSetBackgroundService(env, baseActivity, on, jTitle, jText);
	if(env->ExceptionCheck())
		env->ExceptionClear();
	env->DeleteLocalRef(jTitle);
	env->DeleteLocalRef(jText);
}

std::string ApplicationContext::networkAddresses() const
{
	auto env = thisThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jstring()> jNetAddresses{env, baseActivity, "netAddresses", "()Ljava/lang/String;"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jNetAddresses)
	{
		env->ExceptionClear();
		return {};
	}
	auto jStr = jNetAddresses(env, baseActivity);
	if(env->ExceptionCheck())
	{
		env->ExceptionClear();
		return {};
	}
	if(!jStr)
		return {};
	std::string list{std::string_view{JNI::StringChars{env, jStr}}};
	env->DeleteLocalRef(jStr);
	return list;
}

void ApplicationContext::setMulticastLock(bool on) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jboolean)> jSetMulticastLock{env, baseActivity, "setMulticastLock", "(Z)V"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jSetMulticastLock)
	{
		env->ExceptionClear();
		return;
	}
	jSetMulticastLock(env, baseActivity, on);
	if(env->ExceptionCheck())
		env->ExceptionClear();
}

bool ApplicationContext::setMobileNetwork(bool on) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jboolean(jboolean)> jSetMobileNetwork{env, baseActivity, "setMobileNetwork", "(Z)Z"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jSetMobileNetwork)
	{
		env->ExceptionClear();
		return false;
	}
	bool asked = jSetMobileNetwork(env, baseActivity, on);
	if(env->ExceptionCheck())
	{
		env->ExceptionClear();
		return false;
	}
	return asked;
}

bool ApplicationContext::setVoiceCallMode(bool on) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jboolean(jboolean)> jSetVoiceCallMode{env, baseActivity, "setVoiceCallMode", "(Z)Z"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jSetVoiceCallMode)
	{
		env->ExceptionClear();
		return false;
	}
	bool isOn = jSetVoiceCallMode(env, baseActivity, on);
	if(env->ExceptionCheck())
	{
		env->ExceptionClear();
		return false;
	}
	return isOn;
}

uint64_t ApplicationContext::mobileNetwork() const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jlong()> jMobileNetwork{env, baseActivity, "mobileNetwork", "()J"};
	if(!jMobileNetwork)
	{
		env->ExceptionClear();
		return 0;
	}
	auto handle = jMobileNetwork(env, baseActivity);
	if(env->ExceptionCheck())
	{
		env->ExceptionClear();
		return 0;
	}
	return uint64_t(handle);
}

void ApplicationContext::setClipboardText(std::string_view text) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jstring)> jSetClipboardText{env, baseActivity, "setClipboardText", "(Ljava/lang/String;)V"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jSetClipboardText)
	{
		env->ExceptionClear();
		return;
	}
	auto jText = env->NewStringUTF(std::string{text}.c_str());
	jSetClipboardText(env, baseActivity, jText);
	if(env->ExceptionCheck())
		env->ExceptionClear();
	env->DeleteLocalRef(jText);
}

std::string ApplicationContext::clipboardText() const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jstring()> jClipboardText{env, baseActivity, "clipboardText", "()Ljava/lang/String;"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jClipboardText)
	{
		env->ExceptionClear();
		return {};
	}
	auto jStr = jClipboardText(env, baseActivity);
	if(env->ExceptionCheck())
	{
		env->ExceptionClear();
		return {};
	}
	if(!jStr)
		return {};
	std::string text{std::string_view{JNI::StringChars{env, jStr}}};
	env->DeleteLocalRef(jStr);
	return text;
}

bool ApplicationContext::shareText(std::string_view text) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<jboolean(jstring)> jShareText{env, baseActivity, "shareText", "(Ljava/lang/String;)Z"};
	// a Java method the APK doesn't have (stripped, older build): the feature is just off
	if(!jShareText)
	{
		env->ExceptionClear();
		return false;
	}
	auto jText = env->NewStringUTF(std::string{text}.c_str());
	bool ok = jShareText(env, baseActivity, jText);
	if(env->ExceptionCheck())
	{
		env->ExceptionClear();
		ok = false;
	}
	env->DeleteLocalRef(jText);
	return ok;
}

void ApplicationContext::openURL(CStringView url) const
{
	auto env = mainThreadJniEnv();
	auto baseActivity = baseActivityObject();
	JNI::InstMethod<void(jstring)> jOpenURL{env, baseActivity, "openURL", "(Ljava/lang/String;)V"};
	jOpenURL(env, baseActivity, env->NewStringUTF(url));
}

bool ApplicationContext::hasSystemPathPicker() const { return androidSDK() >= 21; }

bool ApplicationContext::showSystemPathPicker()
{
	return application().openDocumentTreeIntent(mainThreadJniEnv(), act, baseActivityObject());
}

bool ApplicationContext::hasSystemDocumentPicker() const { return androidSDK() >= 19; }

bool ApplicationContext::showSystemDocumentPicker()
{
	return application().openDocumentIntent(mainThreadJniEnv(), act, baseActivityObject());
}

bool ApplicationContext::showSystemCreateDocumentPicker()
{
	return application().createDocumentIntent(mainThreadJniEnv(), act, baseActivityObject());
}

void ApplicationContext::setAcceptIPC(bool on, const char *) { application().acceptsIntents = on; }

}
