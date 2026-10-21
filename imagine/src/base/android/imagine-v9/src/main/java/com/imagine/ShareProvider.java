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

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileNotFoundException;

// Hands the files in <cache>/share to the app picked in the share sheet,
// read only, as content://<package>.share/<file name>
public final class ShareProvider extends ContentProvider
{
	static final String dirName = "share";

	static String authority(android.content.Context ctx)
	{
		return ctx.getPackageName() + ".share";
	}

	private File fileFor(Uri uri) throws FileNotFoundException
	{
		String name = uri.getLastPathSegment();
		if(name == null || name.contains("/") || name.equals("..") || name.equals("."))
			throw new FileNotFoundException();
		File f = new File(new File(getContext().getCacheDir(), dirName), name);
		if(!f.isFile())
			throw new FileNotFoundException();
		return f;
	}

	@Override public boolean onCreate() { return true; }

	@Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException
	{
		if(mode != null && !mode.equals("r"))
			throw new SecurityException("read only");
		return ParcelFileDescriptor.open(fileFor(uri), ParcelFileDescriptor.MODE_READ_ONLY);
	}

	@Override public String getType(Uri uri)
	{
		String name = uri.getLastPathSegment();
		if(name != null && name.toLowerCase().endsWith(".png"))
			return "image/png";
		return "application/octet-stream";
	}

	@Override public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder)
	{
		File f;
		try
		{
			f = fileFor(uri);
		}
		catch(FileNotFoundException e)
		{
			return null;
		}
		if(projection == null)
			projection = new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
		java.util.ArrayList<String> cols = new java.util.ArrayList<String>();
		java.util.ArrayList<Object> vals = new java.util.ArrayList<Object>();
		for(String col : projection)
		{
			if(OpenableColumns.DISPLAY_NAME.equals(col))
			{
				cols.add(col);
				vals.add(f.getName());
			}
			else if(OpenableColumns.SIZE.equals(col))
			{
				cols.add(col);
				vals.add(f.length());
			}
		}
		MatrixCursor cursor = new MatrixCursor(cols.toArray(new String[0]), 1);
		cursor.addRow(vals.toArray());
		return cursor;
	}

	@Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
	@Override public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) { throw new UnsupportedOperationException(); }
	@Override public int delete(Uri uri, String selection, String[] selectionArgs) { throw new UnsupportedOperationException(); }
}
