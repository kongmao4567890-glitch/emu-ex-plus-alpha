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

package com.imagine;

import android.widget.TextView;
import android.widget.PopupWindow;
import android.app.NativeActivity;
import android.app.GameManager;
import android.app.GameState;
import android.content.Intent;
import android.content.Context;
import android.graphics.drawable.Icon;
import android.os.Vibrator;
import android.os.Bundle;
import android.os.Environment;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.os.PowerManager;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewConfiguration;
import android.view.Window;
import android.view.WindowManager;
import android.view.Display;
import android.view.InputDevice;
import android.view.Gravity;
import android.view.DisplayCutout;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.util.DisplayMetrics;
import android.media.AudioManager;
import android.net.Uri;
import android.content.res.AssetManager;
import android.view.inputmethod.InputMethodManager;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothSocket;
import android.content.pm.Signature;
import android.content.pm.PackageManager;
import android.content.pm.ShortcutManager;
import android.content.pm.ShortcutInfo;
import android.content.ContentResolver;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.File;
import android.util.Log;
import android.provider.DocumentsContract;
import java.util.Date;
import java.util.ArrayList;
import java.text.DateFormat;

// This class is also named BaseActivity to prevent shortcuts from breaking with previous SDK < 9 APKs

public final class BaseActivity extends NativeActivity implements AudioManager.OnAudioFocusChangeListener
{
	private static final String logTag = "BaseActivity";
	static native void onContentRectChanged(long nativeUserData,
		int left, int top, int right, int bottom, int windowWidth, int windowHeight);
	static native void displayEnumerated(long nativeUserData, Display dpy, int id, float refreshRate,
		long presentationDeadline, int rotation, DisplayMetrics metrics);
	static native void inputDeviceEnumerated(long nativeUserData,
		int devID, InputDevice dev, String name, int src, int kbType,
		int jsAxisBits, int vendorProductId, boolean isPowerButton);
	static native void uriPicked(long nativeUserData, String uri, String name);
	static native boolean uriFileListed(long nativeUserData, String uri, String name, boolean isDir);
	static native void pictureTranslated(long nativeUserData, String error, String[] src, String[] dst, int[] rects);
	static native void textEntered(long nativeUserData, String text);
	private static final int commonUILayoutFlags = View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
		| View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
	private Display defaultDpy;
	private long activityResultNativeUserData;
	private static final int REQUEST_OPEN_DOCUMENT_TREE = 1;
	private static final int REQUEST_BT_ON = 2;
	private static final int REQUEST_OPEN_DOCUMENT = 3;

	int deviceFlags()
	{
		// keep in sync with AndroidApplication.hh
		final int permanentMenuKeyBit = 1;
		final int displayCutoutBit = 1 << 1;
		final int handleRotationAnimationBit = 1 << 2;
		final int sustainedPerformanceModeBit = 1 << 3;
		int flags = 0;
		if(android.os.Build.VERSION.SDK_INT >= 14)
		{
			if(ViewConfiguration.get(this).hasPermanentMenuKey())
				flags |= permanentMenuKeyBit;
		}
		if(android.os.Build.VERSION.SDK_INT >= 29)
		{
			DisplayCutout cutout = defaultDpy.getCutout();
			if(cutout != null)
				flags |= displayCutoutBit;
		}
		if(android.os.Build.VERSION.SDK_INT <= 10)
		{
			// Use our on rotation animation on Gingerbread OS versions
			if(!android.os.Build.DISPLAY.contains("cyano")) // CM7 provides its own animation
				flags |= handleRotationAnimationBit;
		}
		if(android.os.Build.VERSION.SDK_INT >= 24)
		{
			PowerManager powerManager = (PowerManager)getSystemService(POWER_SERVICE);
			if(powerManager.isSustainedPerformanceModeSupported())
				flags |= sustainedPerformanceModeBit;
		}
		return flags;
	}

	boolean packageIsInstalled(String name)
	{
		boolean found = false;
		try
		{
			getPackageManager().getPackageInfo(name, 0);
			found = true;
		}
		catch(PackageManager.NameNotFoundException e)
		{
		}
		return found;
	}

	int mainDisplayRotation()
	{
		return defaultDpy.getRotation();
	}

	static long getPresentationDeadlineNanos(Display dpy)
	{
		if(android.os.Build.VERSION.SDK_INT >= 21)
		{
			return dpy.getPresentationDeadlineNanos();
		}
		return 16666666; // assume 16ms
	}

	void enumDisplays(long nativeUserData)
	{
		displayEnumerated(nativeUserData, defaultDpy, Display.DEFAULT_DISPLAY,
			defaultDpy.getRefreshRate(), getPresentationDeadlineNanos(defaultDpy),
			defaultDpy.getRotation(), getResources().getDisplayMetrics());
		if(android.os.Build.VERSION.SDK_INT >= 17)
		{
			DisplayListenerHelper.enumPresentationDisplays(this, nativeUserData);
		}
	}

	void enumInputDevices(long nativeUserData)
	{
		if(android.os.Build.VERSION.SDK_INT >= 12)
		{
			InputDeviceHelper.enumInputDevices(this, nativeUserData);
		}
	}

	String filesDir()
	{
		return getFilesDir().getAbsolutePath();
	}
	
	String cacheDir()
	{
		return getCacheDir().getAbsolutePath();
	}

	String extMediaDir()
	{
		File[] dirs = getExternalMediaDirs();
		for(File d: dirs)
		{
			if(d != null)
				return d.getAbsolutePath();
		}
		return "";
	}

	static String extStorageDir()
	{
		return Environment.getExternalStorageDirectory().getAbsolutePath();
	}

	static String devName()
	{
		return android.os.Build.DEVICE;
	}
	
	Vibrator systemVibrator()
	{
		Vibrator vibrator = (Vibrator)getSystemService(Context.VIBRATOR_SERVICE);
		boolean hasVibrator = vibrator != null ? true : false;
		if(hasVibrator && android.os.Build.VERSION.SDK_INT >= 11)
		{
			// check if a vibrator is really present
			hasVibrator = vibrator.hasVibrator();
		}
		return hasVibrator ? vibrator : null;
	}
	
	AudioManager audioManager()
	{
		return (AudioManager)getSystemService(Context.AUDIO_SERVICE);
	}
	
	@Override public void onAudioFocusChange(int focusChange)
	{
		//Log.i(logTag, "audio focus change: " focusChange);
	}
	
	void setUIVisibility(int mode)
	{
		if(android.os.Build.VERSION.SDK_INT >= 11)
		{
			int flags = mode | commonUILayoutFlags;
			if((android.os.Build.VERSION.SDK_INT == 16 || android.os.Build.VERSION.SDK_INT == 17)
				&& (mode & View.SYSTEM_UI_FLAG_HIDE_NAVIGATION) == 0)
			{
				// if not hiding navigation, use a "stable" layout so Android 4.1 & 4.2 don't return all 0 view insets
				//Log.i(logTag, "using stable layout");
				flags |= View.SYSTEM_UI_FLAG_LAYOUT_STABLE;
			}
			getWindow().getDecorView().setSystemUiVisibility(flags);
		}
	}

	void setWinFlags(int flags, int mask)
	{
		getWindow().setFlags(flags, mask);
	}

	int winFlags()
	{
		return getWindow().getAttributes().flags;
	}

	Window setMainContentView(long nativeUserData)
	{
		// get rid of NativeActivity's view and layout listener, then add our custom view
		View nativeActivityView = findViewById(android.R.id.content);
		nativeActivityView.getViewTreeObserver().removeGlobalOnLayoutListener(this);
		View contentView;
		if(android.os.Build.VERSION.SDK_INT >= 24)
			contentView = new ContentViewV24(this, nativeUserData);
		else if(android.os.Build.VERSION.SDK_INT >= 16)
			contentView = new ContentViewV16(this, nativeUserData);
		else
			contentView = new ContentViewV9(this, nativeUserData);
		setContentView(contentView);
		contentView.requestFocus();
		return getWindow();
	}

	static void setSystemGestureExclusionRects(Window win, int[] coords)
	{
		if(Build.VERSION.SDK_INT < 29)
			return;
		ArrayList<Rect> rects = new ArrayList<Rect>(coords.length / 4);
		for(int i = 0; i < coords.length; i += 4)
		{
			rects.add(new Rect(coords[i], coords[i+1], coords[i+2], coords[i+3]));
		}
		win.setSystemGestureExclusionRects(rects);
	}

	void addNotification(String onShow, String title, String message)
	{
		NotificationHelper.addNotification(this, onShow, title, message);
	}
	
	void removeNotification()
	{
		NotificationHelper.removeNotification(this);
	}
	
	static native void onBTScanStatus(long nativeBta, int result);
	static native boolean onScanDeviceClass(long nativeBta, int btClass);
	static native void onScanDeviceName(long nativeBta, String name, String addr);
	static native void onBTOn(long nativeBta, boolean success);
	
	BluetoothAdapter btDefaultAdapter(long nativeBta)
	{
		//Log.i(logTag, "btDefaultAdapter()");
		return Bluetooth.defaultAdapter(nativeBta);
	}
	
	int btStartScan(BluetoothAdapter adapter)
	{
		//Log.i(logTag, "btStartScan()");
		return Bluetooth.startScan(this, adapter) ? 1 : 0;
	}
	
	void btCancelScan(BluetoothAdapter adapter)
	{
		Bluetooth.cancelScan(this, adapter);
	}
	
	BluetoothSocket btOpenSocket(BluetoothAdapter adapter, String address, int ch, boolean l2cap)
	{
		//Log.i(logTag, "btOpenSocket()");
		return Bluetooth.openSocket(adapter, address, ch, l2cap);
	}
	
	int btState(BluetoothAdapter adapter)
	{
		return adapter.getState();
	}
	
	void btTurnOn()
	{
		Intent btOn = new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE);
		startActivityForResult(btOn, REQUEST_BT_ON);
	}
	
	@Override protected void onActivityResult(int requestCode, int resultCode, Intent intent)
	{
		if(requestCode == REQUEST_BT_ON)
		{
			onBTOn(Bluetooth.nativeBta, resultCode == RESULT_OK);
		}
		else if(android.os.Build.VERSION.SDK_INT >= 21 && requestCode == REQUEST_OPEN_DOCUMENT_TREE &&
			resultCode == RESULT_OK && intent != null && activityResultNativeUserData != 0)
		{
			final ContentResolver resolver = getContentResolver();
			final Uri uri = intent.getData();
			final int takeFlags = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
			resolver.takePersistableUriPermission(uri, takeFlags);
			final Uri dirUri = DocumentsContract.buildDocumentUriUsingTree(uri, DocumentsContract.getTreeDocumentId(uri));
			final String displayName = ContentResolverUtils.uriDisplayName(resolver, dirUri);
			uriPicked(activityResultNativeUserData, dirUri.toString(), displayName);
			activityResultNativeUserData = 0;
		}
		else if(android.os.Build.VERSION.SDK_INT >= 19 && requestCode == REQUEST_OPEN_DOCUMENT &&
			resultCode == RESULT_OK && intent != null && activityResultNativeUserData != 0)
		{
			// handles both ACTION_OPEN_DOCUMENT & ACTION_CREATE_DOCUMENT
			final ContentResolver resolver = getContentResolver();
			final Uri uri = intent.getData();
			final int takeFlags = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
			resolver.takePersistableUriPermission(uri, takeFlags);
			final String displayName = ContentResolverUtils.uriDisplayName(resolver, uri);
			uriPicked(activityResultNativeUserData, uri.toString(), displayName);
			activityResultNativeUserData = 0;
		}
	}
	
	@Override public void onGlobalLayout()
	{
		// override to make sure NativeActivity's implementation is never called
		// since our content is laid out with BaseContentView
	}
	
	String intentDataPath()
	{
		//Log.i(logTag, "intent action: " + getIntent().getAction());
		String path = null;
		final Uri uri = getIntent().getData();
		if(uri != null)
		{
			final String scheme = uri.getScheme();
			if(scheme != null && scheme.equals("file"))
			{
				path = uri.getPath();
			}
			else
			{
				path = uri.toString();
			}
			//Log.i(logTag, "path: " + path);
			getIntent().setData(null); // data is one-time use
		}
		return path;
	}
	
	void addViewShortcut(String name, String path)
	{
		Intent viewIntent = new Intent(this, BaseActivity.class);
		viewIntent.setAction(Intent.ACTION_VIEW);
		if(path.charAt(0) == '/')
			viewIntent.setData(Uri.parse("file://" + path));
		else
			viewIntent.setData(Uri.parse(path));
		int icon = getResources().getIdentifier("icon", "mipmap", getPackageName());
		if(Build.VERSION.SDK_INT >= Build.VERSION_CODES.O)
		{
			ShortcutManager shortcutManager = getSystemService(ShortcutManager.class);
			ShortcutInfo shortcutInfo = new ShortcutInfo.Builder(this, name)
				.setShortLabel(name)
				.setIcon(Icon.createWithResource(this, icon))
				.setIntent(viewIntent)
				.build();
			shortcutManager.requestPinShortcut(shortcutInfo, null);
		}
		else
		{
			Intent launcherIntent = new Intent();
			launcherIntent.putExtra(Intent.EXTRA_SHORTCUT_INTENT, viewIntent);
			launcherIntent.putExtra(Intent.EXTRA_SHORTCUT_NAME, name);
			final String EXTRA_SHORTCUT_DUPLICATE = "duplicate";
			launcherIntent.putExtra(EXTRA_SHORTCUT_DUPLICATE, false);
			launcherIntent.putExtra(Intent.EXTRA_SHORTCUT_ICON_RESOURCE, Intent.ShortcutIconResource.fromContext(this, icon));
			launcherIntent.setAction("com.android.launcher.action.INSTALL_SHORTCUT");
			sendBroadcast(launcherIntent);
		}
	}
	
	@Override protected void onNewIntent(Intent intent)
	{
		setIntent(intent);
	}
	
	@Override protected void onCreate(Bundle savedInstanceState)
	{
		defaultDpy = getWindowManager().getDefaultDisplay();
		Window win = getWindow();
		win.addFlags(WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN | WindowManager.LayoutParams.FLAG_LAYOUT_INSET_DECOR);
		super.onCreate(savedInstanceState);
		win.setBackgroundDrawable(null);
		win.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_UNSPECIFIED | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_PAN);
		if(android.os.Build.VERSION.SDK_INT >= 11)
		{
			// NativeActivity explicitly sets the window format to RGB_565, this is fine in Android 2.3 since we default to that
			// and call setFormat ourselves, but in >= 3.0 we only use ANativeWindow_setBuffersGeometry so set the format back to
			// the default value to avoid a spurious surface destroy & create the next time the window flags are set since it may
			// cause the screen to flash
			win.setFormat(PixelFormat.UNKNOWN);
		}
		if(android.os.Build.VERSION.SDK_INT >= 35)
		{
			// Disable ARR to restore usage of ANativeWindow_setFrameRate() API
			win.setFrameRatePowerSavingsBalanced(false);
		}
	}
	
	@Override protected void onResume()
	{
		removeNotification();
		super.onResume();
	}
	
	@Override protected void onDestroy()
	{
		//Log.i(logTag, "onDestroy");
		removeNotification();
		super.onDestroy();
	}

	TextEntry newTextEntry(final String initialText, final String promptText,
		int x, int y, int width, int height, int fontSize, long nativeUserData)
	{
		return new TextEntry(this, initialText, promptText, x, y, width, height, fontSize, nativeUserData);
	}

	FontRenderer newFontRenderer()
	{
		return new FontRenderer();
	}

	ChoreographerHelper choreographerHelper(long timerAddr)
	{
		if(android.os.Build.VERSION.SDK_INT < 16)
			return null;
		return new ChoreographerHelper(timerAddr);
	}

	InputDeviceListenerHelper inputDeviceListenerHelper(long nativeUserData)
	{
		if(android.os.Build.VERSION.SDK_INT < 16)
			return null;
		return new InputDeviceListenerHelper(this, nativeUserData);
	}
	
	DisplayListenerHelper displayListenerHelper(long nativeUserData)
	{
		if(android.os.Build.VERSION.SDK_INT < 17)
			return null;
		return new DisplayListenerHelper(this, nativeUserData);
	}
	
	MOGAHelper mogaHelper(long nativeUserData)
	{
		return new MOGAHelper(this, nativeUserData);
	}
	
	PresentationHelper presentation(Display display, long nativeUserData)
	{
		if(android.os.Build.VERSION.SDK_INT < 17)
			return null;
		return new PresentationHelper(this, display, nativeUserData);
	}

	StorageManagerHelper storageManagerHelper()
	{
		if(android.os.Build.VERSION.SDK_INT < 24)
			return null;
		return new StorageManagerHelper();
	}

	void setSustainedPerformanceMode(boolean on)
	{
		if(Build.VERSION.SDK_INT >= Build.VERSION_CODES.N)
		{
			getWindow().setSustainedPerformanceMode(on);
		}
	}
	
	Bitmap makeBitmap(int width, int height, int format)
	{
		Bitmap.Config config = Bitmap.Config.ARGB_8888;
		if(format == 4)
			config = Bitmap.Config.RGB_565;
		return Bitmap.createBitmap(width, height, config);
	}
	
	boolean writePNG(Bitmap bitmap, String path)
	{
		boolean success;
		if(Build.VERSION.SDK_INT >= 12)
		{
			bitmap.setHasAlpha(false);
		}
		try
		{
			if(android.os.Build.VERSION.SDK_INT >= 21 && path.charAt(0) != '/')
			{
				int fd = ContentResolverUtils.openUriFd(getContentResolver(), path,
					ContentResolverUtils.WRITE_BIT | ContentResolverUtils.CREATE_BIT);
				ParcelFileDescriptor pfd = ParcelFileDescriptor.adoptFd(fd);
				ParcelFileDescriptor.AutoCloseOutputStream output = new ParcelFileDescriptor.AutoCloseOutputStream(pfd);
				success = bitmap.compress(Bitmap.CompressFormat.PNG, 100, output);
				output.close();
			}
			else
			{
				FileOutputStream output = new FileOutputStream(path);
				success = bitmap.compress(Bitmap.CompressFormat.PNG, 100, output);
				output.close();
			}
		}
		catch(Exception e)
		{
			success = false;
		}
		bitmap.recycle();
		return success;
	}
	
	Bitmap bitmapDecodeAsset(String name)
	{
		AssetManager assets = getAssets();
		InputStream in;
		try
		{
			in = assets.open(name);
		}
		catch(Exception e)
		{
			return null;
		}
		Bitmap bitmap = BitmapFactory.decodeStream(in);
		return bitmap;
	}
	
	String libDir()
	{
		if(android.os.Build.VERSION.SDK_INT >= 24)
			return null;
		return getApplicationInfo().nativeLibraryDir;
	}
	
	private static String md5Hex(byte[] data) throws java.security.NoSuchAlgorithmException
	{
		byte[] digest = java.security.MessageDigest.getInstance("MD5").digest(data);
		StringBuilder sb = new StringBuilder();
		for(byte b : digest)
			sb.append(String.format("%02x", b & 0xff));
		return sb.toString();
	}

	private static String baiduErrorMessage(String code, String msg)
	{
		switch(code)
		{
			case "52001": return "请求超时，请重试";
			case "52002": return "翻译服务出错，请重试";
			case "52003": return "APP ID 或密钥错误（未授权用户）";
			case "54000": return "缺少必填参数，请检查 APP ID 和密钥";
			case "54001": return "签名错误，请检查密钥";
			case "54003": return "访问频率受限，请稍后再试";
			case "54004": return "账户余额不足";
			case "54005": return "请求过于频繁，请稍后再试";
			case "58000": return "客户端 IP 非法";
			case "58001": return "不支持该语言";
			case "58002": return "服务已关闭，请在百度翻译开放平台开通图片翻译";
			case "69001": return "上传的图片为空";
			case "69002": return "图片过大";
			case "69003": case "69004": return "未识别到文字";
			case "69005": return "图片格式不支持";
			case "69006": return "图片尺寸不符合要求";
			default: return "翻译失败（错误码 " + code + (msg != null && !msg.isEmpty() ? "：" + msg : "") + "）";
		}
	}

	// A dialog with an edit box that takes several lines (pasted cheat lists),
	// answered through textEntered(), with null when canceled
	void inputText(final long nativeUserData, final String title, final String hint,
		final String initialText, final boolean multiline)
	{
		runOnUiThread(new Runnable() { public void run()
		{
			final android.widget.EditText edit = new android.widget.EditText(BaseActivity.this);
			edit.setText(initialText);
			edit.setHint(hint);
			if(multiline)
			{
				edit.setSingleLine(false);
				edit.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE |
					android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
				edit.setMinLines(5);
				edit.setMaxLines(12);
				edit.setGravity(Gravity.TOP | Gravity.LEFT);
				edit.setHorizontallyScrolling(false);
			}
			else
			{
				edit.setSingleLine(true);
			}
			edit.setSelection(edit.getText().length());
			android.widget.FrameLayout frame = new android.widget.FrameLayout(BaseActivity.this);
			int pad = (int)(20 * getResources().getDisplayMetrics().density);
			frame.setPadding(pad, pad / 2, pad, 0);
			frame.addView(edit);
			final boolean[] answered = {false};
			android.app.AlertDialog dialog = new android.app.AlertDialog.Builder(BaseActivity.this,
					android.R.style.Theme_DeviceDefault_Dialog_Alert)
				.setTitle(title)
				.setView(frame)
				.setPositiveButton("确定", new android.content.DialogInterface.OnClickListener()
				{
					public void onClick(android.content.DialogInterface d, int which)
					{
						answered[0] = true;
						textEntered(nativeUserData, edit.getText().toString());
					}
				})
				.setNegativeButton("取消", null)
				.create();
			dialog.setOnDismissListener(new android.content.DialogInterface.OnDismissListener()
			{
				public void onDismiss(android.content.DialogInterface d)
				{
					if(!answered[0])
					{
						answered[0] = true;
						textEntered(nativeUserData, null);
					}
				}
			});
			dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
			dialog.show();
			edit.requestFocus();
		}});
	}

	// Game translator: Baidu picture translation of the given 0xAARRGGBB
	// pixels, run on its own thread, answered through pictureTranslated()
	void translatePicture(final long nativeUserData, final int[] pixels, final int width, final int height,
		final String appId, final String secret, final String from, final String to)
	{
		new Thread(new Runnable() { public void run()
		{
			String error = null;
			String[] src = null, dst = null;
			int[] rects = null;
			try
			{
				// old games draw small text: enlarge it (keeping the pixels sharp) so it reads better
				int scale = Math.max(1, Math.min(4, 1024 / Math.max(width, height)));
				Bitmap bitmap = Bitmap.createBitmap(pixels, width, height, Bitmap.Config.ARGB_8888);
				if(scale > 1)
					bitmap = Bitmap.createScaledBitmap(bitmap, width * scale, height * scale, false);
				java.io.ByteArrayOutputStream jpeg = new java.io.ByteArrayOutputStream();
				bitmap.compress(Bitmap.CompressFormat.JPEG, 92, jpeg);
				byte[] image = jpeg.toByteArray();
				String salt = Long.toString(System.currentTimeMillis());
				String cuid = "APICUID", mac = "mac";
				String sign = md5Hex((appId + md5Hex(image) + salt + cuid + mac + secret).getBytes("UTF-8"));
				String query = "from=" + from + "&to=" + to + "&appid=" + java.net.URLEncoder.encode(appId, "UTF-8") +
					"&salt=" + salt + "&cuid=" + cuid + "&mac=" + mac + "&version=3&paste=0&sign=" + sign;
				java.net.HttpURLConnection conn = (java.net.HttpURLConnection)
					java.net.URI.create("https://fanyi-api.baidu.com/api/trans/sdk/picture?" + query).toURL().openConnection();
				String boundary = "----EXEmuTranslate" + salt;
				conn.setDoOutput(true);
				conn.setRequestMethod("POST");
				conn.setConnectTimeout(15000);
				conn.setReadTimeout(30000);
				conn.setRequestProperty("Content-Type", "multipart/form-data; boundary=" + boundary);
				java.io.OutputStream os = conn.getOutputStream();
				os.write(("--" + boundary + "\r\nContent-Disposition: form-data; name=\"image\"; filename=\"image.jpg\"\r\n" +
					"Content-Type: image/jpeg\r\n\r\n").getBytes("UTF-8"));
				os.write(image);
				os.write(("\r\n--" + boundary + "--\r\n").getBytes("UTF-8"));
				os.close();
				InputStream is = conn.getResponseCode() < 400 ? conn.getInputStream() : conn.getErrorStream();
				java.io.ByteArrayOutputStream body = new java.io.ByteArrayOutputStream();
				byte[] buff = new byte[8192];
				int read;
				while(is != null && (read = is.read(buff)) > 0)
					body.write(buff, 0, read);
				if(is != null)
					is.close();
				conn.disconnect();
				org.json.JSONObject json = new org.json.JSONObject(body.toString("UTF-8"));
				String code = json.optString("error_code", "0");
				if(!code.isEmpty() && !code.equals("0"))
				{
					error = baiduErrorMessage(code, json.optString("error_msg"));
				}
				else
				{
					org.json.JSONObject data = json.optJSONObject("data");
					org.json.JSONArray content = data != null ? data.optJSONArray("content") : null;
					int n = content != null ? content.length() : 0;
					src = new String[n];
					dst = new String[n];
					rects = new int[n * 4];
					for(int i = 0; i < n; i++)
					{
						org.json.JSONObject c = content.getJSONObject(i);
						src[i] = c.optString("src");
						dst[i] = c.optString("dst");
						String[] r = c.optString("rect").trim().split("\\s+");
						for(int k = 0; k < 4 && k < r.length; k++)
						{
							try { rects[i * 4 + k] = Integer.parseInt(r[k]) / scale; }
							catch(NumberFormatException e) { rects[i * 4 + k] = 0; }
						}
					}
				}
			}
			catch(Exception e)
			{
				error = "网络错误：" + e.getMessage();
			}
			pictureTranslated(nativeUserData, error, src, dst, rects);
		}}).start();
	}

	// battery level * 10000 + temperature in tenths of a degree C, -1 if unknown
	int batteryStatus()
	{
		try
		{
			Intent status = registerReceiver(null, new android.content.IntentFilter(Intent.ACTION_BATTERY_CHANGED));
			if(status == null)
				return -1;
			int level = status.getIntExtra(android.os.BatteryManager.EXTRA_LEVEL, -1);
			int scale = status.getIntExtra(android.os.BatteryManager.EXTRA_SCALE, 100);
			int temp = status.getIntExtra(android.os.BatteryManager.EXTRA_TEMPERATURE, 0);
			if(level < 0 || scale <= 0)
				return -1;
			int percent = level * 100 / scale;
			temp = Math.max(0, Math.min(temp, 9999));
			return percent * 10000 + temp;
		}
		catch(Exception e)
		{
			return -1;
		}
	}

	boolean requestPermission(String permission)
	{
		if(android.os.Build.VERSION.SDK_INT < 23)
			return true;
		if(android.os.Build.VERSION.SDK_INT >= 30 && permission.equals("android.permission.WRITE_EXTERNAL_STORAGE"))
		{
			// Scoped storage: WRITE_EXTERNAL_STORAGE no longer grants anything, listing
			// other apps' files on shared storage needs "all files access" instead,
			// which is only granted from its system settings page
			if(Environment.isExternalStorageManager())
				return true;
			try
			{
				startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
					Uri.parse("package:" + getPackageName())));
			}
			catch(Exception e)
			{
				try
				{
					startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
				}
				catch(Exception e2) {}
			}
			return false;
		}
		if(checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED)
			return true;
		requestPermissions(new String[]{permission}, 0);
		return false;
	}

	boolean hasPermission(String permission)
	{
		if(android.os.Build.VERSION.SDK_INT < 23)
			return true;
		return checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
	}

	void makeErrorPopup(String text)
	{
		TextView view = new TextView(this);
		view.setText(text);
		final PopupWindow win = new PopupWindow(view, ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
		final View contentView = findViewById(android.R.id.content);
		contentView.post(new Runnable() {
			public void run() {
				win.showAtLocation(contentView, Gravity.CENTER, 0, 0);
			}
		});
	}

	private static boolean askedNotificationPermission;

	// 「后台运行」: the foreground service that keeps a game running while away
	void setBackgroundService(boolean on, String title, String text)
	{
		try
		{
			if(!on)
			{
				BackgroundService.stop(this);
				return;
			}
			// its notification only shows once notifications are allowed
			if(Build.VERSION.SDK_INT >= 33 && !askedNotificationPermission &&
				checkSelfPermission("android.permission.POST_NOTIFICATIONS") != PackageManager.PERMISSION_GRANTED)
			{
				askedNotificationPermission = true;
				requestPermissions(new String[]{"android.permission.POST_NOTIFICATIONS"}, 0);
			}
			BackgroundService.start(this, title, text);
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "background service: " + e);
		}
	}

	// 「联机对战」: this device's network addresses, "interface address broadcast" per line
	String netAddresses()
	{
		StringBuilder sb = new StringBuilder();
		try
		{
			java.util.Enumeration<java.net.NetworkInterface> ifs = java.net.NetworkInterface.getNetworkInterfaces();
			while(ifs != null && ifs.hasMoreElements())
			{
				java.net.NetworkInterface ni = ifs.nextElement();
				if(!ni.isUp() || ni.isLoopback())
					continue;
				for(java.net.InterfaceAddress ia : ni.getInterfaceAddresses())
				{
					java.net.InetAddress a = ia.getAddress();
					if(a == null)
						continue;
					String host = a.getHostAddress();
					int zone = host.indexOf('%');
					if(zone >= 0)
						host = host.substring(0, zone);
					java.net.InetAddress bc = ia.getBroadcast();
					String bcast = bc != null ? bc.getHostAddress() : "-";
					sb.append(ni.getName()).append(' ').append(host).append(' ').append(bcast).append('\n');
				}
			}
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "network addresses: " + e);
		}
		return sb.toString();
	}

	private android.net.wifi.WifiManager.MulticastLock multicastLock;

	void setMulticastLock(boolean on)
	{
		try
		{
			if(on)
			{
				if(multicastLock == null)
				{
					android.net.wifi.WifiManager wifi = (android.net.wifi.WifiManager)getApplicationContext().getSystemService(Context.WIFI_SERVICE);
					if(wifi == null)
						return;
					multicastLock = wifi.createMulticastLock("emuex-netplay");
					multicastLock.setReferenceCounted(false);
				}
				multicastLock.acquire();
			}
			else if(multicastLock != null && multicastLock.isHeld())
			{
				multicastLock.release();
			}
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "multicast lock: " + e);
		}
	}

	// 「联机对战」: mobile data kept up alongside Wi-Fi, for a netplay connection the Wi-Fi
	// can't get through (its sockets are sent that way natively, android_setsocknetwork())
	private android.net.ConnectivityManager.NetworkCallback mobileCallback;
	private volatile long mobileHandle;

	// true when it's been asked for: on Wi-Fi or Ethernet, Android 6+
	boolean setMobileNetwork(boolean on)
	{
		if(Build.VERSION.SDK_INT < 23)
			return false;
		try
		{
			android.net.ConnectivityManager cm = (android.net.ConnectivityManager)getSystemService(Context.CONNECTIVITY_SERVICE);
			if(cm == null)
				return false;
			if(!on)
			{
				if(mobileCallback != null)
					cm.unregisterNetworkCallback(mobileCallback);
				mobileCallback = null;
				mobileHandle = 0;
				return false;
			}
			if(mobileCallback != null)
				return true;
			android.net.Network active = cm.getActiveNetwork();
			android.net.NetworkCapabilities caps = active != null ? cm.getNetworkCapabilities(active) : null;
			if(caps == null || caps.hasTransport(android.net.NetworkCapabilities.TRANSPORT_CELLULAR) ||
				!(caps.hasTransport(android.net.NetworkCapabilities.TRANSPORT_WIFI) ||
					caps.hasTransport(android.net.NetworkCapabilities.TRANSPORT_ETHERNET)))
				return false; // on mobile data already, or no network
			android.net.NetworkRequest req = new android.net.NetworkRequest.Builder()
				.addTransportType(android.net.NetworkCapabilities.TRANSPORT_CELLULAR)
				.addCapability(android.net.NetworkCapabilities.NET_CAPABILITY_INTERNET)
				.build();
			mobileCallback = new android.net.ConnectivityManager.NetworkCallback()
			{
				@Override public void onAvailable(android.net.Network n) { mobileHandle = n.getNetworkHandle(); }
				@Override public void onLost(android.net.Network n) { if(mobileHandle == n.getNetworkHandle()) mobileHandle = 0; }
				@Override public void onUnavailable() { mobileHandle = 0; }
			};
			cm.requestNetwork(req, mobileCallback);
			return true;
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "mobile network: " + e);
			mobileCallback = null;
			mobileHandle = 0;
			return false;
		}
	}

	// its Network.getNetworkHandle() once it's up, 0 before
	long mobileNetwork()
	{
		return mobileHandle;
	}

	// 「联机对战」 voice chat over the phone's own speaker: the phone's call mode, whose echo
	// cancelling takes the speaker's sound (the game's too) out of the microphone, as other
	// games' voice chat does. Not with earphones (no echo, and it would move Bluetooth audio
	// to the low quality call link). True when it's on.
	private int savedAudioMode = -1; // the audio thread's
	private boolean savedSpeakerphone;
	private boolean voiceCallMode;
	private java.util.concurrent.ExecutorService audioModeThread;

	// The switch itself on a thread of its own: on some phones setMode() takes seconds
	// while the audio hardware changes over, the app's main thread mustn't wait for it
	// (the system closes apps that don't answer). The streams already open get moved
	// over by the system (the app opens them again when told they were cut off).
	boolean setVoiceCallMode(boolean on)
	{
		try
		{
			final AudioManager am = (AudioManager)getSystemService(Context.AUDIO_SERVICE);
			if(am == null)
				return false;
			if(audioModeThread == null)
				audioModeThread = java.util.concurrent.Executors.newSingleThreadExecutor();
			if(!on)
			{
				if(!voiceCallMode)
					return false;
				voiceCallMode = false;
				audioModeThread.execute(new Runnable()
				{
					@Override public void run()
					{
						try
						{
							if(savedAudioMode != -1)
							{
								am.setSpeakerphoneOn(savedSpeakerphone);
								am.setMode(savedAudioMode);
								savedAudioMode = -1;
							}
						}
						catch(Throwable e)
						{
							Log.w("BaseActivity", "voice call mode off: " + e);
						}
					}
				});
				return false;
			}
			if(voiceCallMode)
				return true;
			if(earphonesConnected(am))
				return false;
			voiceCallMode = true;
			audioModeThread.execute(new Runnable()
			{
				@Override public void run()
				{
					try
					{
						if(savedAudioMode == -1)
						{
							savedAudioMode = am.getMode();
							savedSpeakerphone = am.isSpeakerphoneOn();
						}
						am.setMode(AudioManager.MODE_IN_COMMUNICATION);
						am.setSpeakerphoneOn(true); // the loudspeaker, not the earpiece
					}
					catch(Throwable e)
					{
						Log.w("BaseActivity", "voice call mode: " + e);
					}
				}
			});
			return true;
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "voice call mode: " + e);
			return false;
		}
	}

	private static boolean earphonesConnected(AudioManager am)
	{
		if(Build.VERSION.SDK_INT >= 23)
		{
			for(android.media.AudioDeviceInfo d : am.getDevices(AudioManager.GET_DEVICES_OUTPUTS))
			{
				switch(d.getType())
				{
					case android.media.AudioDeviceInfo.TYPE_WIRED_HEADSET:
					case android.media.AudioDeviceInfo.TYPE_WIRED_HEADPHONES:
					case android.media.AudioDeviceInfo.TYPE_BLUETOOTH_A2DP:
					case android.media.AudioDeviceInfo.TYPE_BLUETOOTH_SCO:
					case android.media.AudioDeviceInfo.TYPE_USB_HEADSET:
					case android.media.AudioDeviceInfo.TYPE_USB_DEVICE:
						return true;
				}
			}
			return false;
		}
		return am.isWiredHeadsetOn() || am.isBluetoothA2dpOn();
	}

	String clipboardText()
	{
		try
		{
			android.content.ClipboardManager cm = (android.content.ClipboardManager)getSystemService(Context.CLIPBOARD_SERVICE);
			if(cm == null || !cm.hasPrimaryClip())
				return "";
			android.content.ClipData clip = cm.getPrimaryClip();
			if(clip == null || clip.getItemCount() == 0)
				return "";
			CharSequence text = clip.getItemAt(0).coerceToText(this);
			return text != null ? text.toString() : "";
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "clipboard read: " + e);
			return "";
		}
	}

	boolean shareText(String text)
	{
		try
		{
			Intent intent = new Intent(Intent.ACTION_SEND);
			intent.setType("text/plain");
			intent.putExtra(Intent.EXTRA_TEXT, text);
			startActivity(Intent.createChooser(intent, "发送给好友"));
			return true;
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "share text: " + e);
			return false;
		}
	}

	void setClipboardText(String text)
	{
		try
		{
			android.content.ClipboardManager cm = (android.content.ClipboardManager)getSystemService(Context.CLIPBOARD_SERVICE);
			if(cm != null)
				cm.setPrimaryClip(android.content.ClipData.newPlainText("text", text));
		}
		catch(Throwable e)
		{
			Log.w("BaseActivity", "clipboard: " + e);
		}
	}

	// The system share sheet for files in <cache>/share, given by name
	boolean shareFiles(String[] names, String mimeType)
	{
		if(names == null || names.length == 0)
			return false;
		try
		{
			return startShare(names, mimeType);
		}
		catch(Throwable e)
		{
			return false;
		}
	}

	private boolean startShare(String[] names, String mimeType)
	{
		ArrayList<Uri> uris = new ArrayList<Uri>();
		String authority = ShareProvider.authority(this);
		for(String name : names)
			uris.add(new Uri.Builder().scheme(ContentResolver.SCHEME_CONTENT).authority(authority).appendPath(name).build());
		Intent intent;
		if(uris.size() == 1)
		{
			intent = new Intent(Intent.ACTION_SEND);
			intent.putExtra(Intent.EXTRA_STREAM, uris.get(0));
		}
		else
		{
			intent = new Intent(Intent.ACTION_SEND_MULTIPLE);
			intent.putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris);
		}
		intent.setType(mimeType);
		if(Build.VERSION.SDK_INT >= 16)
		{
			android.content.ClipData clip = android.content.ClipData.newRawUri(names[0], uris.get(0));
			for(int i = 1; i < uris.size(); i++)
				clip.addItem(new android.content.ClipData.Item(uris.get(i)));
			intent.setClipData(clip);
		}
		intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
		try
		{
			Intent chooser = Intent.createChooser(intent, "分享");
			chooser.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
			startActivity(chooser);
			return true;
		}
		catch(Exception e)
		{
			return false;
		}
	}

	void openURL(String url)
	{
		Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
		try
		{
			startActivity(intent);
		}
		catch(Exception e)
		{
			//Log.e(logTag, "error starting activity for URL:" + url);
		}
	}

	static String formatDateTime(long time)
	{
		return DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.MEDIUM).format(new Date(time));
	}

	void setGameState(boolean isLoading, int state)
	{
		if(Build.VERSION.SDK_INT < 33)
			return;
		GameManager gameManager = getSystemService(GameManager.class);
		if(gameManager == null)
			return;
		GameState gameState = new GameState(isLoading, state);
		gameManager.setGameState(gameState);
	}

	// Storage Access Framework support

	boolean openDocumentTree(long nativeUserData)
	{
		if(android.os.Build.VERSION.SDK_INT < 21)
			return false;
		activityResultNativeUserData = nativeUserData;
		Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
		try
		{
			startActivityForResult(intent, REQUEST_OPEN_DOCUMENT_TREE);
		}
		catch(Exception e)
		{
			return false;
		}
		return true;
	}

	boolean openDocument(long nativeUserData)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return false;
		activityResultNativeUserData = nativeUserData;
		Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
		intent.addCategory(Intent.CATEGORY_OPENABLE);
		// ROM and disc image types mostly have no registered MIME type (or a
		// text/* one, like .cue), so don't filter by type
		intent.setType("*/*");
		try
		{
			startActivityForResult(intent, REQUEST_OPEN_DOCUMENT);
		}
		catch(Exception e)
		{
			return false;
		}
		return true;
	}

	boolean createDocument(long nativeUserData)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return false;
		activityResultNativeUserData = nativeUserData;
		Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
		intent.addCategory(Intent.CATEGORY_OPENABLE);
		intent.setType("application/octet-stream");
		try
		{
			startActivityForResult(intent, REQUEST_OPEN_DOCUMENT);
		}
		catch(Exception e)
		{
			return false;
		}
		return true;
	}

	int openUriFd(String uriStr, int flags)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return -1;
		return ContentResolverUtils.openUriFd(getContentResolver(), uriStr, flags);
	}

	boolean uriExists(String uriStr)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return false;
		return ContentResolverUtils.uriExists(getContentResolver(), uriStr);
	}

	String uriLastModified(String uriStr)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return null;
		return ContentResolverUtils.uriLastModified(getContentResolver(), uriStr);
	}

	long uriLastModifiedTime(String uriStr)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return 0;
		return ContentResolverUtils.uriLastModifiedTime(getContentResolver(), uriStr);
	}

	String uriDisplayName(String uriStr)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return null;
		return ContentResolverUtils.uriDisplayName(getContentResolver(), uriStr);
	}

	int uriFileType(String uriStr)
	{
		// enum values are defined in FSDefs.hh
		if(android.os.Build.VERSION.SDK_INT < 19)
			return 0;
		String t =  ContentResolverUtils.uriMimeType(getContentResolver(), uriStr);
		if(t.isEmpty())
			return -1; // not found
		if(t.equals(DocumentsContract.Document.MIME_TYPE_DIR))
			return 2;
		return 1; // regular file
	}

	boolean deleteUri(String uriStr, boolean isDir)
	{
		if(android.os.Build.VERSION.SDK_INT < 19)
			return false;
		return ContentResolverUtils.deleteUri(getContentResolver(), uriStr, isDir);
	}

	boolean renameUri(String oldUriStr, String newUriStr)
	{
		if(android.os.Build.VERSION.SDK_INT < 24)
			return false;
		return ContentResolverUtils.renameUri(getContentResolver(), oldUriStr, newUriStr);
	}

	boolean createDirUri(String uriStr)
	{
		if(android.os.Build.VERSION.SDK_INT < 21)
			return false;
		return ContentResolverUtils.createDirUri(getContentResolver(), uriStr);
	}

	boolean listUriFiles(long nativeUserData, String uriStr)
	{
		if(android.os.Build.VERSION.SDK_INT < 21)
			return false;
		return ContentResolverUtils.listUriFiles(getContentResolver(), nativeUserData, uriStr);
	}
}
