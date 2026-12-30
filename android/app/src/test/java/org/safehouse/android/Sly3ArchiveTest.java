package org.safehouse.android;

import java.io.File;
import java.io.IOException;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import static org.junit.Assert.*;

public class Sly3ArchiveTest {
    @Rule public TemporaryFolder cache = new TemporaryFolder();

    @Test public void pickerCodesStayInRange() {
        NativeBridge.ArchiveRequest task = new NativeBridge.ArchiveRequest(0);
        assertEquals(NativeBridge.ArchiveRequest.FIRST, task.next().request);
        task = new NativeBridge.ArchiveRequest(NativeBridge.ArchiveRequest.LAST);
        assertEquals(NativeBridge.ArchiveRequest.FIRST, task.next().request);
    }

    @Test public void cancelWhileCopyingLeavesCleanupWithWorker() throws IOException {
        NativeBridge.ArchiveRequest task = new NativeBridge.ArchiveRequest(NativeBridge.ArchiveRequest.FIRST);
        File temp = cache.newFile();
        task.cancel();
        assertThrows(IOException.class, () -> task.publish(temp));
        assertEquals("", task.take()[2]);
        assertTrue(temp.exists()); // The bridge's copy error path owns it.
    }

    @Test public void cancelAfterCopyRemovesUnclaimedCacheFile() throws IOException {
        NativeBridge.ArchiveRequest task = new NativeBridge.ArchiveRequest(NativeBridge.ArchiveRequest.FIRST);
        File temp = cache.newFile();
        task.publish(temp);
        task.cancel();
        assertFalse(temp.exists());
        assertEquals("", task.take()[2]);
    }

    @Test public void pickerReplacementCannotTakeBackAHandedOffFile() throws IOException {
        NativeBridge.ArchiveRequest task = new NativeBridge.ArchiveRequest(NativeBridge.ArchiveRequest.FIRST);
        task.pending = true;
        File temp = cache.newFile();
        task.publish(temp);
        assertEquals("", task.take()[2]);
        task.pending = false;
        assertEquals(temp.getAbsolutePath(), task.take()[2]);
        assertEquals("", task.take()[2]);
        NativeBridge.ArchiveRequest next = task.next();
        assertNotEquals(task.request, next.request);
        assertTrue(task.cancelled);
        assertFalse(next.cancelled);
        assertTrue(temp.exists()); // Owned by the native importer.
    }
}
