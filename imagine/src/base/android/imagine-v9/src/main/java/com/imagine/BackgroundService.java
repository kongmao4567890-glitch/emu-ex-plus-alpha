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

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;

// Keeps the process alive and the CPU awake while a game runs in the
// background, shown as an ongoing notification that brings the app back
public final class BackgroundService extends Service
{
	static final String channelId = "background";
	static final int notificationId = 2;
	private PowerManager.WakeLock wakeLock;

	static void start(Context ctx, String title, String text)
	{
		Intent intent = new Intent(ctx, BackgroundService.class);
		intent.putExtra("title", title);
		intent.putExtra("text", text);
		if(Build.VERSION.SDK_INT >= 26)
			ctx.startForegroundService(intent);
		else
			ctx.startService(intent);
	}

	static void stop(Context ctx)
	{
		ctx.stopService(new Intent(ctx, BackgroundService.class));
	}

	@Override public IBinder onBind(Intent intent) { return null; }

	@Override public int onStartCommand(Intent intent, int flags, int startId)
	{
		String title = intent != null ? intent.getStringExtra("title") : null;
		String text = intent != null ? intent.getStringExtra("text") : null;
		try
		{
			Notification notification = makeNotification(title != null ? title : "", text != null ? text : "");
			if(Build.VERSION.SDK_INT >= 29)
				startForeground(notificationId, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
			else
				startForeground(notificationId, notification);
		}
		catch(Throwable e)
		{
			stopSelf();
			return START_NOT_STICKY;
		}
		if(wakeLock == null)
		{
			try
			{
				PowerManager pm = (PowerManager)getSystemService(Context.POWER_SERVICE);
				wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, getPackageName() + ":background");
				wakeLock.setReferenceCounted(false);
				wakeLock.acquire();
			}
			catch(Throwable e)
			{
				wakeLock = null;
			}
		}
		return START_NOT_STICKY;
	}

	@Override public void onDestroy()
	{
		if(wakeLock != null)
		{
			try { wakeLock.release(); } catch(Throwable e) {}
			wakeLock = null;
		}
		super.onDestroy();
	}

	@SuppressWarnings("deprecation")
	private Notification makeNotification(String title, String text)
	{
		int icon = getResources().getIdentifier("icon", "mipmap", getPackageName());
		Intent open = getPackageManager().getLaunchIntentForPackage(getPackageName());
		if(open == null)
			open = new Intent(this, BaseActivity.class);
		open.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
		int piFlags = Build.VERSION.SDK_INT >= 23 ? PendingIntent.FLAG_IMMUTABLE : 0;
		PendingIntent contentIntent = PendingIntent.getActivity(this, 0, open, piFlags);
		Notification.Builder builder;
		if(Build.VERSION.SDK_INT >= 26)
		{
			NotificationManager nm = (NotificationManager)getSystemService(Context.NOTIFICATION_SERVICE);
			NotificationChannel channel = new NotificationChannel(channelId, "后台运行", NotificationManager.IMPORTANCE_LOW);
			channel.setShowBadge(false);
			nm.createNotificationChannel(channel);
			builder = new Notification.Builder(this, channelId);
		}
		else
		{
			builder = new Notification.Builder(this);
		}
		builder.setSmallIcon(icon)
			.setContentTitle(title)
			.setContentText(text.isEmpty() ? "点击返回游戏" : text + " · 点击返回游戏")
			.setContentIntent(contentIntent)
			.setOngoing(true);
		if(Build.VERSION.SDK_INT >= 16)
			return builder.build();
		return builder.getNotification();
	}
}
