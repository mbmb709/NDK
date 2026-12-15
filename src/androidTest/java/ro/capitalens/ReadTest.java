package ro.capitalens;
import org.junit.Test;
import static org.junit.Assert.*;
import com.google.android.gms.tasks.Tasks;
import com.google.mlkit.vision.common.InputImage;
import com.google.mlkit.vision.text.*;
import com.google.mlkit.vision.text.latin.TextRecognizerOptions;
import androidx.test.platform.app.InstrumentationRegistry;
import android.graphics.Bitmap;
public class ReadTest {
 @Test public void cities()throws Exception{
  Label db=new Label(InstrumentationRegistry.getInstrumentation().getTargetContext());
  assertNull(db.match("123 ABC 456"));assertNull(db.match("11:37 London"));
  assertNull(Label.crop(new int[690*250],690,250,125));
  TextRecognizer ocr=TextRecognition.getClient(TextRecognizerOptions.DEFAULT_OPTIONS);
  for(String name:new String[]{"Abuja","Paris","Berlin","London","Tokyo","București","New Delhi","Madrid","Ottawa","Cairo"}){
   Bitmap crop=Label.example(name);assertNotNull(name,crop);
   String raw=Tasks.await(ocr.process(InputImage.fromBitmap(crop,0))).getText();
   String k=db.match(raw);
   if(k==null)k=db.match(Tasks.await(ocr.process(InputImage.fromBitmap(Label.contrast(crop),0))).getText());
   assertEquals(name+" / "+raw,db.countries.get(Label.key(name)),db.countries.get(k));
   if(name.equals("Abuja"))assertEquals("Nigeria",db.countries.get(k));
  }
  ocr.close();
 }
}
