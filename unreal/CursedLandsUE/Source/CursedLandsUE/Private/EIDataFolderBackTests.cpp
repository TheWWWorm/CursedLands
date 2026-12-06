#if WITH_DEV_AUTOMATION_TESTS
// AUD-eadfbb8: the data screen closed (Back) while an import of the document picker's copies still runs. The
// screen's destructor abandoned only the picker request; the copies in use by the import were removed only when
// the import finished on a screen still open, so they stayed in import-picked. They now go with the screen, after
// the import has stopped. The picker's own unread-answer and late-answer cases are AUD-05f104b and AUD-08035d4.
#include "EIDataFolder.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

class FEIDataFolderBackTest : public FAutomationTestBase
{
public:
	FEIDataFolderBackTest(const FString& InName) : FAutomationTestBase(InName, false) {}
	virtual EAutomationTestFlags GetTestFlags() const override { return EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter; }
	virtual uint32 GetRequiredDeviceNum() const override { return 1; }
	virtual FString GetTestSourceFileName() const override { return __FILE__; }
	virtual int32 GetTestSourceFileLine() const override { return __LINE__; }
protected:
	virtual void GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const override
	{
		OutBeautifiedNames.Add(GetBeautifiedTestName());
		OutTestCommands.Add(FString());
	}
	virtual FString GetBeautifiedTestName() const override { return TEXT("CursedLands.Setup.Picker.BackMidImportRemovesTheCopies"); }
	virtual bool RunTest(const FString& Parameters) override
	{
		// A picked copy as GameActivity.eiCopyPicked stages it: import-picked/<pick>-<n>/<name>.
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/EIDataFolderBack/import-picked"));
		const FString Folder = Root / TEXT("7-0");
		const FString Copy = Folder / TEXT("setup.exe");
		IFileManager::Get().DeleteDirectory(*Root, false, true);
		if (!TestTrue(TEXT("a staged copy"), FFileHelper::SaveStringToFile(TEXT("not an installer"), *Copy))) return false;
		{
			TSharedRef<SEIDataFolder> Screen = SNew(SEIDataFolder);
			// The picker's answer under import (SEIDataFolder::Tick): the copies are kept for the importer.
			Screen->PickedCopies.Paths = {Copy};
			Screen->Import.Start({Copy}, false, TEXT("ei"));
			TestTrue(TEXT("the import runs"), Screen->ImportBusy());
		}  // Back: the screen goes while the import is still busy (no Tick saw it finish)
		TestFalse(TEXT("the copy is removed with the screen (before: left in import-picked)"), FPaths::FileExists(Copy));
		TestFalse(TEXT("its staging folder too"), FPaths::DirectoryExists(Folder));
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Root), false, true);
		return !HasAnyErrors();
	}
};
namespace { FEIDataFolderBackTest FEIDataFolderBackTestInstance(TEXT("FEIDataFolderBackTest")); }
#endif
