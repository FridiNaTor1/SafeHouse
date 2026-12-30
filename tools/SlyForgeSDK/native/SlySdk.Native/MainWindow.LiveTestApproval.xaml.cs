using System.Windows;

namespace SlySdk.Native;

public partial class LiveTestApproval : Window
{
    internal LiveTestApproval() { InitializeComponent(); Loaded += (_, _) => Cancel.Focus(); }
    private void Confirm(object sender, RoutedEventArgs e) => DialogResult = true;
    private void Decline(object sender, RoutedEventArgs e) => DialogResult = false;
}
