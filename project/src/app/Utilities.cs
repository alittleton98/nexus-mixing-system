using System.Windows;
using System.Runtime.CompilerServices;


internal static partial class NMS_Utilities
{
    // Matches the native log prefix from nexus_util::LogTimestamp(), e.g. "[14:03:27.512] "
    public static string LogTimestamp()
    {
        return $"[{DateTime.Now:HH:mm:ss.fff}] ";
    }

    public static void DisplayLog(string message, [CallerMemberName] string caller = "")
    {
        Console.WriteLine($"{LogTimestamp()}{caller} | {message}");
    }

    public static void WarningLog(string message, [CallerMemberName] string caller = "")
    {
        Console.WriteLine($"{LogTimestamp()}WARNING: {caller} | {message}");
    }

    public static void ErrorLog(string message, [CallerMemberName] string caller = "")
    {
        Console.WriteLine($"{LogTimestamp()}ERROR: {caller} | {message}");
        MessageBox.Show($"ERROR: {caller} | {message}", "Error", MessageBoxButton.OK, MessageBoxImage.Error);
    }

    public static void FatalErrorLog(string message, bool ShouldThrowMessage = true, [CallerMemberName] string caller = "")
    {
        Console.WriteLine($"{LogTimestamp()}ERROR: {caller} | {message}");
        if (ShouldThrowMessage)
        {
            MessageBoxResult result = MessageBox.Show($"ERROR: {caller} | {message}", "Error", MessageBoxButton.OK, MessageBoxImage.Error);
            if (result == MessageBoxResult.OK)
            {
                Environment.Exit(1);
            }
        }
    }
}
